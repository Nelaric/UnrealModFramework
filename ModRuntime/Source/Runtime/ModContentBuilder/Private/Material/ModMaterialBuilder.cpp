// Copyright (c) 2026 Nelaric Contributors
/** @file ModMaterialBuilder.cpp
 * @brief Selects a trusted renderer permutation on the game thread.
 */
#include "ModMaterialBuilder.h"

#include "ModMaterialShaderMap.h"

#include "DataDrivenShaderPlatformInfo.h"
#include "HAL/PlatformMemory.h"
#include "Material/ModMaterialProgram.h"
#include "ModDerivedData.h"
#include "RHI.h"
#include "UObject/Package.h"

namespace ModContent
{
/// Immutable once the game thread transfers the profile to a worker.
struct FMaterialMapCatalog
{
	TMap<FString, MaterialMaps::FProgram> Programs;
	FString Identity;
	FName Platform;
};

namespace MaterialMaps
{
bool CaptureVariant(FMaterialResource& Resource, FProgram& Program)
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
	FMaterialResource* Active = Material.GetMaterialResource(GMaxRHIFeatureLevel);
	if (!Active || !CaptureVariant(*Active, Program))
	{
		return false;
	}
	for (int32 Index = 0; Index < EMaterialQualityLevel::Num; ++Index)
	{
		const auto Quality = static_cast<EMaterialQualityLevel::Type>(Index);
		FMaterialResource* Other = Material.GetMaterialResource(GMaxRHIFeatureLevel, Quality);
		if (Other && Other != Active && Other->GetGameThreadShaderMap() && !CaptureVariant(*Other, Program))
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
	TArray<FString> Fields{TEXT("UMF.MaterialMaps.3"), Catalog.Platform.ToString()};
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

bool CaptureMaterialMaps(FModPlatformProfile& Profile, const TMap<FString, FString>& Requests,
                         TConstArrayView<FSoftObjectPath> Paths, FString& Error)
{
	check(IsInGameThread());
	if (Paths.Num() != Requests.Num())
	{
		Error = TEXT("The set of requested host materials changed during preparation.");
		return false;
	}
	auto Catalog = MakeShared<FMaterialMapCatalog, ESPMode::ThreadSafe>();
	Catalog->Platform = FDataDrivenShaderPlatformInfo::GetName(GMaxRHIShaderPlatform);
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
		const FString Key = Digest(Program.Bindings);
		const auto* Expected = Requests.Find(Path.ToString().ToLower());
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
	if (Slot.Version != MaterialIR::ProgramVersion || !Slot.Dependencies.IsEmpty() || Slot.Input.IsEmpty() ||
	    Slot.Input.Num() > MaterialIR::MaxProgramSize)
	{
		Error = TEXT("Invalid material program reference.");
		return false;
	}
	if (!Profile.MaterialMaps)
	{
		Error = TEXT("The host has no active cooked shader program catalog.");
		return false;
	}
	const FMaterialMapCatalog& Catalog = *Profile.MaterialMaps;
	const auto* Program = Catalog.Programs.Find(Digest(Slot.Input));
	if (!Program || Program->Bindings != Slot.Input)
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
	Result.Bytes = Program->Stream;
	Out = MoveTemp(Result);
	return true;
}
} // namespace ModContent
