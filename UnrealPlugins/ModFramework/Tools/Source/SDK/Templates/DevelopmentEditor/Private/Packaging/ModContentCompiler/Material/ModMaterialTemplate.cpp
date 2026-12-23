// Copyright (c) 2026 Nelaric Contributors
/** @file ModMaterialTemplate.cpp
 * @brief Compares shader graphs before emitting host program imports.
 */
#include "ModMaterialTemplate.h"

#include "ModSurfaceCompiler.h"

#include "Material/ModMaterialProgram.h"
#include "Material/ModMaterialRoots.h"
#include "Material/ModSurfaceProgram.h"
#include "Materials/MaterialInstanceConstant.h"

#include "AssetRegistry/ARFilter.h"
#include "AssetRegistry/AssetData.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "Modules/ModuleManager.h"
#include "Serialization/ObjectAndNameAsStringProxyArchive.h"
#include "UObject/Package.h"
#include "UObject/SoftObjectPtr.h"
#include "UObject/UObjectIterator.h"
#include "UObject/UnrealType.h"

namespace Mod::Editor
{
namespace MaterialGraph
{
using namespace ModContent;

constexpr int32 MaxGraphBytes = 32 * 1024 * 1024;
constexpr int32 MaxExpressions = 32768;
constexpr int32 MaxCandidateLoads = 32;

/// Bounded archive for comparing two authoring graphs in the same engine.
class FGraphWriter final : public FMemoryWriter
{
public:
	explicit FGraphWriter(TArray<uint8>& Out) : FMemoryWriter(Out, true)
	{
		ArNoDelta = true;
	}

	void Serialize(void* Data, int64 Count) override
	{
		if (IsError() || Count < 0 || Tell() < 0 || Tell() > MaxGraphBytes - Count)
		{
			SetError();
			return;
		}
		FMemoryWriter::Serialize(Data, Count);
	}
};

/** @brief Encodes expression references as ordered node indices.
 * @details External function, texture and parameter collection bindings
 * keep their object paths. The local slot number replaces the Mod path.
 */
class FGraphArchive final : public FObjectAndNameAsStringProxyArchive
{
public:
	explicit FGraphArchive(FArchive& Bytes) : FObjectAndNameAsStringProxyArchive(Bytes, false)
	{
	}

	bool Record(UMaterialInterface& Material)
	{
		if (!Material.IsEditorOnlyDataValid())
		{
			return false;
		}
		OwnerPath = Material.GetPathName();
		PackagePath = Material.GetOutermost()->GetName();
		TArray<UObject*> Nodes{&Material, Material.GetEditorOnlyData()};
		if (UMaterial* Base = Cast<UMaterial>(&Material))
		{
			if (Base->GetExpressions().Num() > MaxExpressions)
			{
				return false;
			}
			for (UMaterialExpression* Expression : Base->GetExpressions())
			{
				Nodes.Add(Expression);
			}
		}
		for (int32 Index = 0; Index < Nodes.Num(); ++Index)
		{
			if (!IsValid(Nodes[Index]) || Ids.Contains(Nodes[Index]))
			{
				return false;
			}
			Ids.Add(Nodes[Index], Index);
		}

		// No platform shader generator is invoked here. Comparing every
		// input preserves switches that are inactive in the author's RHI.
		int32 Count = Nodes.Num();
		InnerArchive << Count;
		for (UObject* Node : Nodes)
		{
			UClass* Type = Node->GetClass();
			FString ClassPath = Type->GetPathName();
			InnerArchive << ClassPath;
			Type->SerializeTaggedProperties(*this, reinterpret_cast<uint8*>(Node), Type, nullptr);
			if (IsError() || InnerArchive.IsError())
			{
				return false;
			}
		}
		return true;
	}

	bool ShouldSkipProperty(const FProperty* Property) const override
	{
		const FName Field = Property->GetFName();
		const UClass* Class = Property->GetOwnerClass();
		// A duplicate gets fresh lighting and shader cache identities.
		// Preserve every input to compilation, even editor-only pins and
		// switches, while excluding state specific to editing the asset.
		if (Class == UMaterialInterface::StaticClass() &&
		    (Field == TEXT("LightingGuid") || Field == TEXT("bIncludedInBaseGame") ||
		     Field == TEXT("AssetImportData") || Field == TEXT("ThumbnailInfo") ||
		     Field == TEXT("LayerParameterExpansion") || Field == TEXT("ParameterOverviewExpansion") ||
		     Field == TEXT("PreviewMesh") || Field == TEXT("TextureStreamingDataVersion") ||
		     Field == TEXT("TextureStreamingData")))
		{
			return true;
		}
		if (Class == UMaterial::StaticClass() &&
		    (Field == TEXT("StateId") || Field == TEXT("EditorX") || Field == TEXT("EditorY") ||
		     Field == TEXT("EditorPitch") || Field == TEXT("EditorYaw")))
		{
			return true;
		}
		if ((Class == UMaterialInstanceConstant::StaticClass() && Field == TEXT("ParameterStateId")) ||
		    (Field == TEXT("EditorComments") && Property->GetOwnerStruct() &&
		     Property->GetOwnerStruct()->GetFName() == TEXT("MaterialExpressionCollection")))
		{
			return true;
		}
		if (Class == UMaterialExpression::StaticClass() &&
		    (Field == TEXT("MaterialExpressionEditorX") || Field == TEXT("MaterialExpressionEditorY") ||
		     Field == TEXT("MaterialExpressionGuid") || Field == TEXT("Desc") || Field == TEXT("MenuCategories") ||
		     Field == TEXT("bRealtimePreview") || Field == TEXT("bCommentBubbleVisible") ||
		     Field == TEXT("bCollapsed") || Field == TEXT("bHidePreviewWindow")))
		{
			return true;
		}
		// A constant instance owns these uniform values. They never
		// select a permutation, even when it overrides static inputs too.
		if (Class == UMaterialInstance::StaticClass() &&
		    (Field == TEXT("ScalarParameterValues") || Field == TEXT("VectorParameterValues") ||
		     Field == TEXT("DoubleVectorParameterValues")))
		{
			return true;
		}
		return FObjectAndNameAsStringProxyArchive::ShouldSkipProperty(Property);
	}

	using FObjectAndNameAsStringProxyArchive::operator<<;

	FArchive& operator<<(UObject*& Value) override
	{
		const int32* Id = Ids.Find(Value);
		int32 Index = Id ? *Id : INDEX_NONE;
		InnerArchive << Index;
		if (!Id)
		{
			FString Path = Value ? LocalPath(Value->GetPathName()) : FString();
			InnerArchive << Path;
		}
		return *this;
	}

	FArchive& operator<<(FObjectPtr& Value) override
	{
		UObject* Object = Value.Get();
		return *this << Object;
	}

	FArchive& operator<<(FWeakObjectPtr& Value) override
	{
		UObject* Object = Value.Get();
		return *this << Object;
	}

	FArchive& operator<<(FSoftObjectPtr& Value) override
	{
		FSoftObjectPath Path = Value.ToSoftObjectPath();
		return *this << Path;
	}

	FArchive& operator<<(FSoftObjectPath& Value) override
	{
		FString Path = LocalPath(Value.ToString());
		InnerArchive << Path;
		return *this;
	}

private:
	FString LocalPath(const FString& Path) const
	{
		// A moved package can retain private subobjects and soft links.
		// Only the exact owner prefix changes. External paths are literal.
		if (Path == OwnerPath || Path.StartsWith(OwnerPath + TEXT(":")))
		{
			return TEXT("$Owner") + Path.Mid(OwnerPath.Len());
		}
		return Path == PackagePath ? TEXT("$Package") : Path;
	}

	FString OwnerPath;
	FString PackagePath;
	TMap<const UObject*, int32> Ids;
};

bool EncodeGraph(UMaterialInterface& Material, TArray<uint8>& Graph)
{
	FGraphWriter Bytes(Graph);
	FGraphArchive Archive(Bytes);
	return Archive.Record(Material);
}

// Headless commandlets may never perform the Editor's initial scan.
TArray<FAssetData> LookupTemplates(const UMaterialInterface& Source, const TArray<FString>& Roots)
{
	IAssetRegistry& Registry = FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry")).Get();
	Registry.ScanPathsSynchronous(Roots, false);
	FARFilter Filter;
	Filter.ClassPaths.Add(Source.GetClass()->GetClassPathName());
	for (const FString& Root : Roots)
	{
		Filter.PackagePaths.Add(FName(*Root));
	}
	Filter.bRecursivePaths = true;
	Filter.bIncludeOnlyOnDiskAssets = true;
	Filter.WithoutPackageFlags = PKG_EditorOnly | PKG_UncookedOnly | PKG_Developer | PKG_NotExternallyReferenceable |
	                             PKG_TransientFlags | PKG_PlayInEditor;
	TArray<FAssetData> Assets;
	Registry.GetAssets(Filter, Assets);
	Assets.RemoveAll(
	    [&](const FAssetData& Asset)
	    {
		    return Asset.AssetName != Source.GetFName() || !Asset.IsTopLevelAsset() || Asset.IsRedirector() ||
		           !MaterialIR::IsTemplatePackage(Asset.PackageName.ToString(), Roots);
	    });
	Assets.Sort([](const FAssetData& Left, const FAssetData& Right)
	            { return Left.PackageName.LexicalLess(Right.PackageName); });
	return Assets;
}

bool Eligible(const UMaterialInterface& Source, const UMaterialInterface& Other, const TArray<FString>& Roots)
{
	return Other.GetClass() == Source.GetClass() && MaterialIR::IsTemplate(Other) && Other.IsEditorOnlyDataValid() &&
	       MaterialIR::IsTemplatePackage(Other.GetOutermost()->GetName(), Roots);
}

TArray<UMaterialInterface*> ResidentTemplates(UMaterialInterface& Source, const TArray<FString>& Roots)
{
	TArray<UMaterialInterface*> Candidates;
	for (TObjectIterator<UMaterialInterface> It; It; ++It)
	{
		if (!Eligible(Source, **It, Roots))
		{
			continue;
		}
		if (const UMaterial* Base = Cast<UMaterial>(&Source))
		{
			const auto* Other = static_cast<const UMaterial*>(*It);
			if (Base->MaterialDomain != Other->MaterialDomain ||
			    Base->GetExpressions().Num() != Other->GetExpressions().Num())
			{
				continue;
			}
		}
		else if (static_cast<UMaterialInstance&>(Source).Parent != static_cast<UMaterialInstance*>(*It)->Parent)
		{
			continue;
		}
		Candidates.Add(*It);
	}
	Candidates.Sort(
	    [&](const UMaterialInterface& A, const UMaterialInterface& B)
	    {
		    const bool bSameA = A.GetFName() == Source.GetFName();
		    const bool bSameB = B.GetFName() == Source.GetFName();
		    return bSameA != bSameB ? bSameA : A.GetPathName().Compare(B.GetPathName(), ESearchCase::CaseSensitive) < 0;
	    });
	return Candidates;
}

bool MatchProgram(UMaterialInterface& Candidate, const TArray<uint8>& Graph, const TArray<uint8>& Bindings,
                  FResourceSlot& Slot, bool& bMatchedGraph)
{
	TArray<uint8> OtherGraph;
	if (!EncodeGraph(Candidate, OtherGraph) || OtherGraph != Graph)
	{
		return false;
	}
	bMatchedGraph = true;
	TArray<uint8> OtherBindings;
	FMemoryWriter Writer(OtherBindings, true);
	if (!MaterialIR::WriteProgramInputs(Candidate, Writer) || OtherBindings != Bindings)
	{
		return false;
	}
	FResourceSlot Result;
	Result.Kind = TEXT("Material");

	if (!MaterialIR::EncodeProgram(Candidate, Result.Input))
	{
		return false;
	}
	Slot = MoveTemp(Result);
	return true;
}
// UE stores the effective values of unrelated properties even when their
// override flags are clear. Only the flags select a static permutation.
bool HasOtherOverrides(const FMaterialInstanceBasePropertyOverrides& Props)
{
	return Props.bOverride_DitheredLODTransition || Props.bOverride_CastDynamicShadowAsMasked ||
	       Props.bOverride_bIsThinSurface || Props.bOverride_OutputTranslucentVelocity ||
	       Props.bOverride_bHasPixelAnimation || Props.bOverride_bEnableTessellation ||
	       Props.bOverride_DisplacementScaling || Props.bOverride_bEnableDisplacementFade ||
	       Props.bOverride_DisplacementFadeRange || Props.bOverride_MaxWorldPositionOffsetDisplacement ||
	       Props.bOverride_CompatibleWithLumenCardSharing;
}

bool ReadSurfaceBlend(EBlendMode Mode, SurfaceIR::ESurfaceBlend& Out)
{
	using EBlend = SurfaceIR::ESurfaceBlend;
	switch (Mode)
	{
	case BLEND_Opaque:
		Out = EBlend::Opaque;
		return true;
	case BLEND_Masked:
		Out = EBlend::Masked;
		return true;
	case BLEND_Translucent:
		Out = EBlend::Translucent;
		return true;
	case BLEND_Additive:
		Out = EBlend::Additive;
		return true;
	default:
		return false;
	}
}

// ValidateMaterialParent has already checked the persistent chain for cycles.
// Every instance uses the root's expression cache, including the same compact
// texture indices. Scalar, vector and texture overrides stay on their owners.
bool CompileSurfaceInstance(UMaterialInstanceConstant& Instance, FCompiledMaterial& Compiled, FString& Error)
{
	bool bSurfaceOnly = false;
	UMaterialInterface* Current = &Instance;
	while (auto* Layer = Cast<UMaterialInstanceConstant>(Current))
	{
		const auto& Props = Layer->BasePropertyOverrides;
		if (!Layer->Parent || Layer->HasStaticParameters() || HasOtherOverrides(Props) ||
		    (Layer->bHasStaticPermutationResource && !Props.bOverride_OpacityMaskClipValue &&
		     !Props.bOverride_TwoSided && !Props.bOverride_BlendMode && !Props.bOverride_ShadingModel) ||
		    &Layer->GetCachedExpressionData() != &Layer->Parent->GetCachedExpressionData())
		{
			Error = TEXT("Unsupported static parameters, base overrides or local expression cache on ") +
			        Layer->GetPathName();
			return false;
		}
		// A cached value belonging to a different edit would select a shader
		// that disagrees with the reflected overrides when the game loads it.
		if (Props.bOverride_ShadingModel && Props.ShadingModel != MSM_DefaultLit && Props.ShadingModel != MSM_Unlit)
		{
			Error =
			    TEXT("Only Default Lit and Unlit are supported for shading model overrides on ") + Layer->GetPathName();
			return false;
		}
		const uint32 Models = Props.bOverride_ShadingModel ? 1u << uint32(Props.ShadingModel)
		                                                   : Layer->Parent->GetShadingModels().GetShadingModelField();
		const EBlendMode Blend =
		    Props.bOverride_BlendMode ? EBlendMode(Props.BlendMode) : Layer->Parent->GetBlendMode();
		const bool bBoth = Props.bOverride_TwoSided ? bool(Props.TwoSided) : Layer->Parent->IsTwoSided();
		const float Clip = Props.bOverride_OpacityMaskClipValue ? Props.OpacityMaskClipValue
		                                                        : Layer->Parent->GetOpacityMaskClipValue();
		if (Layer->IsShadingModelFromMaterialExpression() ||
		    Layer->GetShadingModels().GetShadingModelField() != Models || Layer->GetBlendMode() != Blend ||
		    Layer->IsTwoSided() != bBoth || Layer->GetOpacityMaskClipValue() != Clip ||
		    (Props.bOverride_OpacityMaskClipValue && !SurfaceIR::ValidMaskClip(Clip)))
		{
			Error = TEXT("Invalid or stale surface overrides on ") + Layer->GetPathName();
			return false;
		}
		bSurfaceOnly |= Props.bOverride_TwoSided || Props.bOverride_ShadingModel;
		Current = Layer->Parent;
	}

	auto* Base = Cast<UMaterial>(Current);
	if (!Base || Base->GetClass() != UMaterial::StaticClass() ||
	    !Base->GetOutermost()->GetName().StartsWith(TEXT("/Mod_"), ESearchCase::CaseSensitive))
	{
		Error = TEXT("Surface overrides require a base material in this Mod.");
		return false;
	}
	SurfaceIR::ESurfaceBlend Blend;
	const uint32 Models = Instance.GetShadingModels().GetShadingModelField();
	if (!ReadSurfaceBlend(Instance.GetBlendMode(), Blend) || (bSurfaceOnly && Base->MaterialDomain != MD_Surface) ||
	    (Models != (1u << MSM_DefaultLit) && Models != (1u << MSM_Unlit)))
	{
		Error = TEXT("Unsupported blend mode, shading model or surface-only override.");
		return false;
	}
	FCompiledMaterial Parent;
	return CompileSurface(*Base, Parent, Error) &&
	       SurfaceIR::BuildSurfaceInstance(Parent.Slot, Blend, Models == (1u << MSM_DefaultLit), Instance.IsTwoSided(),
	                                       Instance.GetOpacityMaskClipValue(), Compiled.Slot, Error);
}
} // namespace MaterialGraph

bool ResolveMaterialTemplate(UMaterialInterface& Material, FCompiledMaterial& Compiled, FString& Error)
{
	using namespace MaterialGraph;
	Compiled.Layout = {};
	TArray<uint8> Graph;
	if (!EncodeGraph(Material, Graph))
	{
		Error = TEXT("Cannot capture material expressions and bindings for ") + Material.GetPathName();
		return false;
	}
	TArray<uint8> Bindings;
	FMemoryWriter Writer(Bindings, true);
	if (!MaterialIR::WriteProgramInputs(Material, Writer))
	{
		Error = TEXT("Cannot capture the material parameter and texture layout for ") + Material.GetPathName();
		return false;
	}

	const TArray<FString> Roots = MaterialIR::TemplateRoots();
	bool bMatchedGraph = false;
	const auto Resident = ResidentTemplates(Material, Roots);
	for (UMaterialInterface* Candidate : Resident)
	{
		if (MatchProgram(*Candidate, Graph, Bindings, Compiled.Slot, bMatchedGraph))
		{
			return true;
		}
	}

	const auto Assets = LookupTemplates(Material, Roots);
	int32 Loads = 0;
	for (const FAssetData& Asset : Assets)
	{
		if (Asset.IsAssetLoaded())
		{
			continue;
		}
		if (++Loads > MaxCandidateLoads)
		{
			Error = TEXT("Too many same-name material candidates for ") + Material.GetPathName();
			return false;
		}
		auto* Candidate = Cast<UMaterialInterface>(Asset.GetAsset());
		if (Candidate && Candidate->GetPathName() == Asset.GetObjectPathString() &&
		    Eligible(Material, *Candidate, Roots) &&
		    MatchProgram(*Candidate, Graph, Bindings, Compiled.Slot, bMatchedGraph))
		{
			return true;
		}
	}
	if (!bMatchedGraph && Material.GetClass() == UMaterial::StaticClass())
	{
		FString Reason;
		if (CompileSurface(static_cast<UMaterial&>(Material), Compiled, Reason))
		{
			return true;
		}
		Error = Material.GetPathName() + TEXT(": ") + Reason;
		return false;
	}
	auto* Instance = Cast<UMaterialInstanceConstant>(&Material);
	if (!bMatchedGraph && Instance &&
	    (Instance->BasePropertyOverrides.bOverride_OpacityMaskClipValue ||
	     Instance->BasePropertyOverrides.bOverride_TwoSided || Instance->BasePropertyOverrides.bOverride_BlendMode ||
	     Instance->BasePropertyOverrides.bOverride_ShadingModel))
	{
		FString Reason;
		if (CompileSurfaceInstance(*Instance, Compiled, Reason))
		{
			return true;
		}
		Error = Material.GetPathName() + TEXT(": ") + Reason;
		return false;
	}
	if (bMatchedGraph)
	{
		Error = TEXT("Host material revision, parameter bindings or ordered textures differ for ");
	}
	else if (Assets.IsEmpty() && Resident.IsEmpty())
	{
		Error = TEXT("No eligible engine or runtime plugin material candidate for ");
	}
	else
	{
		Error = TEXT("No equivalent host expression graph or static permutation for ");
	}
	Error += Material.GetPathName();
	return false;
}
} // namespace Mod::Editor
