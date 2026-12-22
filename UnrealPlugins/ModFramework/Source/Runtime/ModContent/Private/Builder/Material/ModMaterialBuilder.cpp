// Copyright (c) 2026 Nelaric Contributors
/** @file ModMaterialBuilder.cpp
 * @brief Binds host shader maps to exact imports and portable surfaces.
 */
#include "ModMaterialBuilder.h"

#include "ModMaterialShaderMap.h"

#include "DataDrivenShaderPlatformInfo.h"
#include "HAL/PlatformMemory.h"
#include "Material/ModMaterialProgram.h"
#include "Material/ModSurfaceProgram.h"
#include "Material/ModVirtualSurfaceOwner.h"
#include "MaterialDomain.h"
#include "ModDerivedData.h"
#include "RHI.h"
#include "RHIStrings.h"
#include "RenderUtils.h"
#include "Serialization/MemoryReader.h"
#include "UObject/Package.h"
#include "UnrealEngine.h"

namespace ModContent
{
/// Immutable once the game thread transfers the profile to a worker.
struct FMaterialMapCatalog
{
	TMap<FString, MaterialMaps::FProgram> Programs;
	FString Identity;
	FName Platform;
	int32 QualityLevel = INDEX_NONE;
	bool bForwardShading = false;
};

namespace MaterialMaps
{
// Both request validation and game-thread capture identify the target
// layout from this closed set of installed base materials.
struct FSurfaceOwner
{
	const TCHAR* Path;
	SurfaceIR::EKind Kind;
};

const FSurfaceOwner* SurfaceOwner(const FString& Path)
{
	uint16 Roles = 0;
	if (const auto* Recipe = SurfaceIR::TextureSurface(SurfaceIR::FindSurfaceOwner(Path, Roles)))
	{
		static constexpr FSurfaceOwner Textured{nullptr, SurfaceIR::EKind::AdditiveTexture};
		static constexpr FSurfaceOwner Solid{nullptr, SurfaceIR::EKind::SolidColor};
		return Recipe->bHasTexture ? &Textured : &Solid;
	}
	static constexpr FSurfaceOwner Owners[] = {{SurfaceIR::TemplatePath, SurfaceIR::EKind::Lit},
	                                           {SurfaceIR::ColorTemplatePath, SurfaceIR::EKind::UnlitColor},
	                                           {SurfaceIR::TextureTemplatePath, SurfaceIR::EKind::UnlitTexture},
	                                           {SurfaceIR::AdditiveTemplatePath, SurfaceIR::EKind::AdditiveTexture}};
	for (const FSurfaceOwner& Owner : Owners)
	{
		if (Path.Equals(Owner.Path, ESearchCase::IgnoreCase))
		{
			return &Owner;
		}
	}
	return nullptr;
}

struct FRequestedMap
{
	FString Owner;
	FString Key;
	uint16 SamplerMask = 0;
};

// The host chooses the shader owner. One material can use different
// sampler tables for its universal and quality-specific maps.
struct FSelection
{
	static constexpr int32 LevelCount = EMaterialQualityLevel::Num + 1;
	SurfaceIR::FProgram Surface;
	TArray<FRequestedMap, TInlineAllocator<LevelCount>> Requests;
	int32 RequestIndices[LevelCount]{};
	bool bSurface = false;

	bool Read(const FResourceSlot& Slot, const FModPlatformProfile& Profile, FString& Error)
	{
		bSurface = SurfaceIR::IsSurface(Slot);
		if (!Slot.Kind.Equals(TEXT("Material"), ESearchCase::CaseSensitive) || !Slot.Dependencies.IsEmpty() ||
		    Slot.Input.IsEmpty() || Slot.Input.Num() > MaterialIR::MaxProgramSize)
		{
			Error = TEXT("Invalid material program reference.");
			return false;
		}
		if (bSurface && !SurfaceIR::Decode(Slot, Surface, Error))
		{
			return false;
		}
		const TArray<uint8>& Binding = bSurface ? Surface.Template : Slot.Input;
		if (bSurface && Binding.Num() == SurfaceIR::SurfaceSelectorSize)
		{
			// Decode has already checked the recipe and graph. No asset
			// path supplied by the Mod can select a different shader owner.
			const auto* Recipe = SurfaceIR::TextureSurface(Binding[0]);
			if (!Recipe)
			{
				Error = TEXT("Unknown portable material shader.");
				return false;
			}
			const SurfaceIR::FTarget Target{Profile.FeatureLevel, Profile.bForwardShading, Profile.bVirtualTexturing};
			for (int32 Level = 0; Level < LevelCount; ++Level)
			{
				const uint16 Mask = Surface.SamplerMask(Target.Permutation(Level));
				int32& Index = RequestIndices[Level];
				Index =
				    Requests.IndexOfByPredicate([Mask](const FRequestedMap& Item) { return Item.SamplerMask == Mask; });
				if (Index == INDEX_NONE)
				{
					uint8 Selector[SurfaceIR::SurfaceSelectorSize];
					SurfaceIR::WriteSurfaceSelector(Binding[0], Mask, Selector);
					Index = Requests.Add(FRequestedMap{SurfaceIR::SurfaceOwnerPath(*Recipe, Mask).ToLower(),
					                                   Digest(MakeArrayView(Selector)), Mask});
					if (Requests[Index].Key.IsEmpty())
					{
						Error = TEXT("Cannot hash the selected host shader.");
						return false;
					}
				}
			}
			return true;
		}
		auto& Request = Requests.AddDefaulted_GetRef();
		FString& Owner = Request.Owner;
		FString& Key = Request.Key;
		FMemoryReader Reader(Binding, true);
		Reader.ArMaxSerializeSize = NAME_SIZE;
		uint8 StaticInstance = 0;
		Reader << StaticInstance << Owner;
		if (Reader.IsError() || StaticInstance > 1 || Owner.IsEmpty() || FCString::Strlen(*Owner) != Owner.Len() ||
		    Owner.Len() >= NAME_SIZE || Owner.Contains(TEXT(":")) || !Owner.Contains(TEXT(".")) ||
		    !Owner.ToLower().Equals(Owner, ESearchCase::CaseSensitive))
		{
			Error = TEXT("Invalid host material selector.");
			return false;
		}
		if (bSurface)
		{
			FString Base;
			Reader << Base;
			const FSurfaceOwner* Expected = SurfaceOwner(Owner);
			if (Reader.IsError() || StaticInstance || !Expected || Expected->Kind != Surface.Kind ||
			    !Base.Equals(Owner, ESearchCase::CaseSensitive))
			{
				Error = TEXT("A portable surface must select the installed base material.");
				return false;
			}
		}
		Key = Digest(Binding);
		if (Key.IsEmpty())
		{
			Error = TEXT("Cannot hash the host material binding.");
			return false;
		}
		return true;
	}
};

bool CaptureVariant(FMaterialResource& Resource, FProgram& Program, const FSurfaceOwner* Surface)
{
	FMaterialShaderMap* Map = Resource.GetGameThreadShaderMap();
	if (!Map || !Map->IsValidForRendering() || !Map->IsCompilationFinalized() || !Map->CompiledSuccessfully() ||
	    Map->GetShaderPlatform() != GMaxRHIShaderPlatform || !Map->GetResource())
	{
		return false;
	}
	const FMaterialShaderMapId& Id = Map->GetShaderMapId();
	if (Id.FeatureLevel != GMaxRHIFeatureLevel || Id.QualityLevel > EMaterialQualityLevel::Num ||
	    Id.CookedShaderMapIdHash == FSHAHash() || !Id.LayoutParams.IsCurrentPlatform())
	{
		return false;
	}
	for (const FVariant& Existing : Program.Variants)
	{
		if (Existing.Map->GetShaderMapId().QualityLevel == Id.QualityLevel)
		{
			// Several quality requests may return the same universal map.
			return Existing.Map.GetReference() == Map;
		}
	}

	FShaderMapResource& Shaders = *Map->GetResource();
	if (Shaders.GetNumShaders() <= 0 || Shaders.GetPlatform() != GMaxRHIShaderPlatform)
	{
		return false;
	}
	FVariant& Variant = Program.Variants.AddDefaulted_GetRef();
	Variant.Map = Map;
	if (Surface)
	{
		CaptureSurfaceLayout(Resource, Variant, Surface->Kind);
	}
	// A library may be closed after dispatch. Capture its identity now so
	// the worker never indexes a detached shared shader resource.
	Variant.CodeHash = OrderedCodeHash(Shaders);
	if (Variant.CodeHash == FSHAHash())
	{
		return false;
	}
	if (Shaders.GetLibraryShaderIndex(0) == INDEX_NONE && Shaders.GetLibraryId() == INDEX_NONE)
	{
		// GetResourceCode may initialize a missing code object. Only the
		// game thread touches this accessor, and only for inline shaders.
		Variant.InlineCode = Map->GetResourceCode();
		if (!Variant.InlineCode || Variant.InlineCode->ShaderCodeResources.Num() != Shaders.GetNumShaders())
		{
			return false;
		}
	}
	return true;
}

bool CaptureProgram(UMaterialInterface& Material, FProgram& Program)
{
	const FSurfaceOwner* Surface =
	    Material.GetClass() == UMaterial::StaticClass() ? SurfaceOwner(Material.GetPathName()) : nullptr;
	FMaterialResource* Active = Material.GetMaterialResource(GMaxRHIFeatureLevel);
	if (!Active || !CaptureVariant(*Active, Program, Surface))
	{
		return false;
	}
	for (int32 Index = 0; Index < EMaterialQualityLevel::Num; ++Index)
	{
		const auto Quality = static_cast<EMaterialQualityLevel::Type>(Index);
		FMaterialResource* Other = Material.GetMaterialResource(GMaxRHIFeatureLevel, Quality);
		if (Other && Other != Active && Other->GetGameThreadShaderMap() && !CaptureVariant(*Other, Program, Surface))
		{
			return false;
		}
	}
	Program.Variants.Sort([](const FVariant& A, const FVariant& B)
	                      { return A.Map->GetShaderMapId().QualityLevel < B.Map->GetShaderMapId().QualityLevel; });
	Program.PackageName = Material.GetOutermost()->GetFName();
	Program.AssetName = Material.GetFName();
	Program.bBaseMaterial = Material.IsA<UMaterial>();
	return MaterialIR::EncodeProgram(Material, Program.Bindings);
}

FString CatalogIdentity(const FMaterialMapCatalog& Catalog)
{
	TArray<FString> Keys;
	Catalog.Programs.GetKeys(Keys);
	Keys.Sort();
	// The active runtime quality can affect which native maps the
	// host retains. Bind that choice before cache lookup.
	TArray<FString> Fields{TEXT("UMF.MaterialMaps.1"), Catalog.Platform.ToString(), LexToString(Catalog.QualityLevel),
	                       LexToString(Catalog.bForwardShading)};
	for (const FString& Key : Keys)
	{
		const FProgram& Program = Catalog.Programs.FindChecked(Key);
		const FString Hash = Digest(Program.Stream);
		if (Hash.IsEmpty())
		{
			return {};
		}
		Fields.Add(Key);
		Fields.Add(Hash);
		for (const FVariant& Variant : Program.Variants)
		{
			const FMaterialShaderMapId& Id = Variant.Map->GetShaderMapId();
			Fields.Add(LexToString(int32(Id.QualityLevel)));
			Fields.Add(Id.CookedShaderMapIdHash.ToString());
			Fields.Add(Variant.Map->GetShaderContentHash().ToString());
			Fields.Add(Variant.CodeHash.ToString());
			Fields.Add(Variant.InlineCode ? TEXT("Inline") : TEXT("Library"));
		}
	}
	return CacheKey(Fields);
}
} // namespace MaterialMaps

bool VisitMaterialRequests(const FResourceSlot& Slot, const FModPlatformProfile& Profile,
                           TFunctionRef<bool(const FString&, const FString&)> Visit, FString& Error)
{
	MaterialMaps::FSelection Selection;
	if (!Selection.Read(Slot, Profile, Error))
	{
		return false;
	}
	for (const auto& Request : Selection.Requests)
	{
		if (!Visit(Request.Owner, Request.Key))
		{
			return false;
		}
	}
	return true;
}

bool CaptureMaterialMaps(FModPlatformProfile& Profile, const TMap<FString, FString>& Requests,
                         TConstArrayView<FSoftObjectPath> Paths, FString& Error)
{
	check(IsInGameThread());
	if (Paths.Num() != Requests.Num())
	{
		Error = TEXT("The set of requested host materials changed during preparation.");
		return false;
	}
	FString ActiveFeature;
	GetFeatureLevelName(GMaxRHIFeatureLevel, ActiveFeature);
	if (ActiveFeature != Profile.FeatureLevel ||
	    Profile.bForwardShading != IsForwardShadingEnabled(GMaxRHIShaderPlatform) ||
	    Profile.bVirtualTexturing != UseVirtualTexturing(GMaxRHIShaderPlatform))
	{
		Error = TEXT("The material renderer settings changed during host shader preparation.");
		return false;
	}
	auto Catalog = MakeShared<FMaterialMapCatalog, ESPMode::ThreadSafe>();
	Catalog->Platform = FDataDrivenShaderPlatformInfo::GetName(GMaxRHIShaderPlatform);
	Catalog->bForwardShading = Profile.bForwardShading;
	// Sample the same cached setting as UMaterial::GetMaterialResource,
	// after streaming and before transferring the maps to the worker.
	Catalog->QualityLevel = static_cast<int32>(GetCachedScalabilityCVars().MaterialQualityLevel);
	for (const auto& Path : Paths)
	{
		auto* Material = Cast<UMaterialInterface>(Path.ResolveObject());
		if (!IsValid(Material) || !MaterialIR::IsTemplate(*Material) || FSoftObjectPath(Material) != Path ||
		    Material->GetOuter() != Material->GetOutermost() ||
		    Material->GetOutermost()->GetFName() != Path.GetLongPackageFName())
		{
			Error = TEXT("The cooked host material is missing or redirected: ") + Path.ToString();
			return false;
		}
		MaterialMaps::FProgram Program;
		if (!MaterialMaps::CaptureProgram(*Material, Program))
		{
			Error = TEXT("No complete native shader map for the selected renderer on ") + Path.ToString();
			return false;
		}
		const auto* Expected = Requests.Find(Path.ToString().ToLower());
		uint16 SamplerMask = 0;
		const uint8 Id = SurfaceIR::FindSurfaceOwner(Path.ToString(), SamplerMask);
		uint8 Selector[SurfaceIR::SurfaceSelectorSize];
		SurfaceIR::WriteSurfaceSelector(Id, SamplerMask, Selector);
		if (Id && Expected && Digest(MakeArrayView(Selector)) == *Expected)
		{
			const auto& Recipe = *SurfaceIR::TextureSurface(Id);
			const auto* Base = Cast<UMaterial>(Material);
			using EBlend = SurfaceIR::ESurfaceBlend;
			const EBlendMode Blend = Recipe.Blend == EBlend::Opaque        ? BLEND_Opaque
			                         : Recipe.Blend == EBlend::Masked      ? BLEND_Masked
			                         : Recipe.Blend == EBlend::Translucent ? BLEND_Translucent
			                                                               : BLEND_Additive;
			if (!Base || !Program.bBaseMaterial || Base->GetBlendMode() != Blend ||
			    bool(Base->bUseAlphaToCoverage) != bool(SamplerMask & SurfaceIR::AlphaToCoverage) ||
			    Base->MaterialDomain != (Recipe.bUI ? MD_UI : MD_Surface) || Base->IsTwoSided() != Recipe.bTwoSided ||
			    Base->GetShadingModels().GetShadingModelField() != (1u << (Recipe.bLit ? MSM_DefaultLit : MSM_Unlit)) ||
			    Base->GetReferencedTextures().Num() !=
			        int32(FPlatformMath::CountBits(uint32(Recipe.ActiveRoles(SamplerMask)))) ||
			    (!Recipe.bUI && (Blend == BLEND_Translucent || Blend == BLEND_Additive) &&
			     Base->TranslucencyPass != (Recipe.bBeforeDOF ? MTP_BeforeDOF : MTP_AfterDOF)))
			{
				Error = TEXT("Incompatible installed texture shader on ") + Path.ToString();
				return false;
			}
			// CatalogIdentity includes the actual shader stream, map and
			// code hashes. The portable key is stable across host cooks.
			for (const auto& Variant : Program.Variants)
			{
				const auto& Layout = Variant.Surface;
				uint64 Lighting = 0;
				for (const int32 Role : {SurfaceIR::LitEmission, SurfaceIR::TintSample})
				{
					if (Layout.Preshaders.TransformVectors[Role] != INDEX_NONE)
					{
						Lighting |= 1ull << Role;
					}
				}
				if (!Layout.ImageSize || Layout.SamplerMask != SamplerMask ||
				    Lighting != (SamplerMask ? Recipe.LightingMask() : 0))
				{
					Error = TEXT("Cooked texture sampler layout does not match the requested surface on ") +
					        Path.ToString();
					return false;
				}
			}
			Program.Bindings.Reset();
			Program.Bindings.Append(Selector, UE_ARRAY_COUNT(Selector));
		}
		const FString Key = Digest(Program.Bindings);
		if (!Expected || Key != *Expected || Catalog->Programs.Contains(Key))
		{
			Error = TEXT("Host shader revision, parameter bindings or texture indices differ on ") + Path.ToString();
			return false;
		}
		Catalog->Programs.Add(Key, MoveTemp(Program));
	}
	Profile.MaterialMaps = MoveTemp(Catalog);
	return true;
}

bool PrepareMaterialStreams(FModPlatformProfile& Profile, TFunctionRef<bool()> IsCancelled, FString& Error)
{
	if (!Profile.MaterialMaps)
	{
		return true;
	}
	auto Catalog = MakeShared<FMaterialMapCatalog, ESPMode::ThreadSafe>(*Profile.MaterialMaps);
	// The input catalog contains only the host maps and their bindings.
	// Include selected disk bytes in all cache keys, even on a warm load.
	const uint64 Limit = FMath::Min<uint64>(128ull * 1024 * 1024, FPlatformMemory::GetStats().AvailablePhysical / 8);
	uint64 Total = 0;
	for (auto& Item : Catalog->Programs)
	{
		if (IsCancelled() || !MaterialMaps::SelectCookedShaderMaps(Item.Value, Catalog->Platform, IsCancelled, Error))
		{
			return false;
		}
		Total += Item.Value.Stream.Num();
		if (Total > Limit)
		{
			Error = TEXT("The requested native material data exceeds the device memory budget.");
			return false;
		}
	}
	Catalog->Identity = MaterialMaps::CatalogIdentity(*Catalog);
	if (Catalog->Identity.IsEmpty())
	{
		Error = TEXT("Cannot compute the host shader program identity.");
		return false;
	}
	Profile.MaterialMaps = MoveTemp(Catalog);
	return true;
}

void MaterialSettings(const FModPlatformProfile& Profile, TArray<FString>& Fields)
{
	Fields.Add(Profile.RHI);
	Fields.Add(Profile.ShaderFormat);
	Fields.Add(Profile.ShaderPlatform);
	Fields.Add(Profile.FeatureLevel);
	Fields.Add(LexToString(Profile.bSharedShaderCode));
	Fields.Add(LexToString(Profile.bNanite));
	Fields.Add(LexToString(Profile.bForwardShading));
	Fields.Add(LexToString(Profile.bVirtualTexturing));
	Fields.Add(Profile.MaterialMaps ? Profile.MaterialMaps->Identity : FString());
}

bool BuildMaterial(const FResourceSlot& Slot, const FModPlatformProfile& Profile, FResourceArtifact& Out,
                   FString& Error)
{
	MaterialMaps::FSelection Selection;
	if (!Selection.Read(Slot, Profile, Error))
	{
		return false;
	}
	if (!Profile.MaterialMaps)
	{
		Error = TEXT("The host has no active cooked shader program catalog.");
		return false;
	}
	const FMaterialMapCatalog& Catalog = *Profile.MaterialMaps;
	const bool bSurface = Selection.bSurface;
	const TArray<uint8>& Binding = bSurface ? Selection.Surface.Template : Slot.Input;
	const bool bLibrary = bSurface && Binding.Num() == SurfaceIR::SurfaceSelectorSize;
	const MaterialMaps::FProgram* Programs[MaterialMaps::FSelection::LevelCount]{};
	for (int32 Level = 0; Level < MaterialMaps::FSelection::LevelCount; ++Level)
	{
		const auto& Request = Selection.Requests[Selection.RequestIndices[Level]];
		const auto* Program = Catalog.Programs.Find(Request.Key);
		if (!Program || (bSurface && !Program->bBaseMaterial) ||
		    (bLibrary
		         ? Program->Bindings.Num() != SurfaceIR::SurfaceSelectorSize || Program->Bindings[0] != Binding[0] ||
		               SurfaceIR::SurfaceFlags(Program->Bindings.GetData()) != Request.SamplerMask
		         : Program->Bindings != Binding))
		{
			Error =
			    TEXT("No resident host material has the requested graph revision, bindings and target permutations.");
			return false;
		}
		if (Catalog.Identity.IsEmpty() || Program->Stream.IsEmpty())
		{
			Error = TEXT("The selected host shader stream has not been authenticated.");
			return false;
		}
		Programs[Level] = Program;
	}
	FResourceArtifact Result;
	if (bSurface)
	{
		if (Catalog.QualityLevel < 0 || Catalog.QualityLevel >= EMaterialQualityLevel::Num)
		{
			Error = TEXT("No active material quality is available for the portable surface.");
			return false;
		}
		const SurfaceIR::FTarget Target{Profile.FeatureLevel, Profile.bForwardShading, Profile.bVirtualTexturing};
		if (!MaterialMaps::SpecializeSurface(Programs, Selection.Surface, Slot, Target, Catalog.QualityLevel,
		                                     Result.Bytes, Error))
		{
			return false;
		}
	}
	else
	{
		Result.Bytes = Programs[0]->Stream;
	}
	Out = MoveTemp(Result);
	return true;
}
} // namespace ModContent
