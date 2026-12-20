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
#include "Material/ModTextureSurfaces.h"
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
	uint32 Version;
};

const FSurfaceOwner* SurfaceOwner(const FString& Path)
{
	if (const auto* Recipe = SurfaceIR::TextureSurface(SurfaceIR::TextureSurfaceId(Path)))
	{
		static constexpr FSurfaceOwner Textured{nullptr, SurfaceIR::EKind::AdditiveTexture,
		                                        SurfaceIR::TextureSurfaceVersion};
		static constexpr FSurfaceOwner Solid{nullptr, SurfaceIR::EKind::SolidColor, SurfaceIR::SolidSurfaceVersion};
		return Recipe->bHasTexture ? &Textured : &Solid;
	}
	static constexpr FSurfaceOwner Owners[] = {
	    {SurfaceIR::TemplatePath, SurfaceIR::EKind::Lit, SurfaceIR::Version},
	    {SurfaceIR::ColorTemplatePath, SurfaceIR::EKind::UnlitColor, SurfaceIR::UnlitVersion},
	    {SurfaceIR::TextureTemplatePath, SurfaceIR::EKind::UnlitTexture, SurfaceIR::UnlitVersion},
	    {SurfaceIR::AdditiveTemplatePath, SurfaceIR::EKind::AdditiveTexture, SurfaceIR::AdditiveVersion}};
	for (const FSurfaceOwner& Owner : Owners)
	{
		if (Path.Equals(Owner.Path, ESearchCase::IgnoreCase))
		{
			return &Owner;
		}
	}
	return nullptr;
}

// Only the exact v2 template selector identifies the installed asset.
// Surface textures and authored parameter names belong to individual
// resources, even when several versions share the same host shader.
struct FSelection
{
	SurfaceIR::FProgram Surface;
	FString Owner;
	FString Key;
	bool bSurface = false;

	bool Read(const FResourceSlot& Slot, FString& Error)
	{
		const bool bNumericOnly = Slot.Version == SurfaceIR::ExpressionVersion ||
		                          Slot.Version == SurfaceIR::MultiInputVersion ||
		                          SurfaceIR::IsExtendedVersion(Slot.Version);
		const bool bAdditive = SurfaceIR::IsTintedVersion(Slot.Version);
		const bool bNamed = Slot.Version == SurfaceIR::NamedVersion || bNumericOnly || bAdditive;
		bSurface = bNamed || Slot.Version == SurfaceIR::Version || Slot.Version == SurfaceIR::UnlitVersion;
		if (!Slot.Kind.Equals(TEXT("Material"), ESearchCase::CaseSensitive) || !Slot.Dependencies.IsEmpty() ||
		    (!bSurface && Slot.Version != MaterialIR::ProgramVersion) || Slot.Input.IsEmpty() ||
		    Slot.Input.Num() > MaterialIR::MaxProgramSize)
		{
			Error = TEXT("Invalid material program reference.");
			return false;
		}
		if (bSurface && !SurfaceIR::Decode(Slot, Surface, Error))
		{
			return false;
		}
		const TArray<uint8>& Binding = bSurface ? Surface.Template : Slot.Input;
		if (SurfaceIR::IsLibraryVersion(Slot.Version))
		{
			// Decode has already checked the recipe and graph. No asset
			// path supplied by the Mod can select a different shader owner.
			const auto* Recipe = Binding.Num() == 1 ? SurfaceIR::TextureSurface(Binding[0]) : nullptr;
			if (!Recipe)
			{
				Error = TEXT("Unknown portable material shader.");
				return false;
			}
			Owner = FString(Recipe->Path).ToLower();
			Key = Digest(Binding);
			return !Key.IsEmpty();
		}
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
			    (bNumericOnly && Expected->Kind != SurfaceIR::EKind::Lit &&
			     Expected->Kind != SurfaceIR::EKind::UnlitColor) ||
			    (bAdditive != (Expected->Kind == SurfaceIR::EKind::AdditiveTexture)) ||
			    (!bNamed && Expected->Version != Slot.Version) || !Base.Equals(Owner, ESearchCase::CaseSensitive))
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
	TArray<FString> Fields{TEXT("UMF.MaterialMaps.9"), Catalog.Platform.ToString(), LexToString(Catalog.QualityLevel),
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

bool GetMaterialRequest(const FResourceSlot& Slot, FString& Owner, FString& Key, FString& Error)
{
	MaterialMaps::FSelection Selection;
	if (!Selection.Read(Slot, Error))
	{
		return false;
	}
	Owner = MoveTemp(Selection.Owner);
	Key = MoveTemp(Selection.Key);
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
	if (ActiveFeature != Profile.FeatureLevel)
	{
		Error = TEXT("The material feature level changed during host shader preparation.");
		return false;
	}
	auto Catalog = MakeShared<FMaterialMapCatalog, ESPMode::ThreadSafe>();
	Catalog->Platform = FDataDrivenShaderPlatformInfo::GetName(GMaxRHIShaderPlatform);
	// Use the same platform query as ShadingPathSwitch while still on the game thread.
	Catalog->bForwardShading = IsForwardShadingEnabled(GMaxRHIShaderPlatform);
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
		const uint8 Id = SurfaceIR::TextureSurfaceId(Path.ToString());
		if (Id && Expected && Digest(MakeArrayView(&Id, 1)) == *Expected)
		{
			const auto& Recipe = *SurfaceIR::TextureSurface(Id);
			const auto* Base = Cast<UMaterial>(Material);
			using EBlend = SurfaceIR::ESurfaceBlend;
			const EBlendMode Blend = Recipe.Blend == EBlend::Opaque        ? BLEND_Opaque
			                         : Recipe.Blend == EBlend::Masked      ? BLEND_Masked
			                         : Recipe.Blend == EBlend::Translucent ? BLEND_Translucent
			                                                               : BLEND_Additive;
			if (!Base || !Program.bBaseMaterial || Base->GetBlendMode() != Blend ||
			    Base->MaterialDomain != (Recipe.bUI ? MD_UI : MD_Surface) || Base->IsTwoSided() != Recipe.bTwoSided ||
			    Base->GetShadingModels().GetShadingModelField() != (1u << (Recipe.bLit ? MSM_DefaultLit : MSM_Unlit)) ||
			    Base->GetReferencedTextures().Num() !=
			        int32(Recipe.bHasTexture) + int32(Recipe.bNormal) + int32(Recipe.bORM) ||
			    (!Recipe.bUI && (Blend == BLEND_Translucent || Blend == BLEND_Additive) &&
			     Base->TranslucencyPass != (Recipe.bBeforeDOF ? MTP_BeforeDOF : MTP_AfterDOF)))
			{
				Error = TEXT("Incompatible installed texture shader on ") + Path.ToString();
				return false;
			}
			// CatalogIdentity includes the actual shader stream, map and
			// code hashes. The portable key is stable across host cooks.
			Program.Bindings.Reset();
			Program.Bindings.Add(Id);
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
	Fields.Add(Profile.MaterialMaps ? Profile.MaterialMaps->Identity : FString());
}

bool BuildMaterial(const FResourceSlot& Slot, const FModPlatformProfile& Profile, FResourceArtifact& Out,
                   FString& Error)
{
	MaterialMaps::FSelection Selection;
	if (!Selection.Read(Slot, Error))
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
	const auto* Program = Catalog.Programs.Find(Selection.Key);
	const TArray<uint8>& Binding = bSurface ? Selection.Surface.Template : Slot.Input;
	if (!Program || Program->Bindings != Binding || (bSurface && !Program->bBaseMaterial))
	{
		Error = TEXT("No resident host material has the requested graph revision, bindings and target permutations.");
		return false;
	}
	if (Catalog.Identity.IsEmpty() || Program->Stream.IsEmpty())
	{
		Error = TEXT("The selected host shader stream has not been authenticated.");
		return false;
	}
	FResourceArtifact Result;
	if (bSurface)
	{
		if (Catalog.QualityLevel < 0 || Catalog.QualityLevel >= EMaterialQualityLevel::Num)
		{
			Error = TEXT("No active material quality is available for the portable surface.");
			return false;
		}
		const SurfaceIR::FTarget Target{Profile.FeatureLevel, Catalog.bForwardShading};
		if (!MaterialMaps::SpecializeSurface(*Program, Selection.Surface, Slot, Target, Catalog.QualityLevel,
		                                     Result.Bytes, Error))
		{
			return false;
		}
	}
	else
	{
		Result.Bytes = Program->Stream;
	}
	Out = MoveTemp(Result);
	return true;
}
} // namespace ModContent
