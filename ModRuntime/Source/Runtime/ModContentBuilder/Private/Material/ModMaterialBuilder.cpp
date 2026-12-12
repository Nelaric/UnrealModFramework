// Copyright (c) 2026 Nelaric Contributors
/** @file ModMaterialBuilder.cpp
 * @brief Selects a trusted renderer permutation on the game thread.
 */
#include "ModMaterialBuilder.h"

#include "ModMaterialShaderMap.h"

#include "DataDrivenShaderPlatformInfo.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformProperties.h"
#include "Material/ModMaterialProgram.h"
#include "Misc/App.h"
#include "ModDerivedData.h"
#include "RHI.h"
#include "UObject/UObjectIterator.h"

namespace ModContent
{
/// Immutable once the game thread transfers the profile to a worker.
struct FMaterialMapCatalog
{
	TMap<FString, MaterialMaps::FProgram> Programs;
	FString Identity;
	FName Platform;
	bool bForceNanite = false;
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
	Program.bBaseMaterial = Material.IsA<UMaterial>();
	return MaterialIR::EncodeProgram(Material, Program.Bindings);
}

FString CatalogIdentity(const FMaterialMapCatalog& Catalog)
{
	TArray<FString> Keys;
	Catalog.Programs.GetKeys(Keys);
	Keys.Sort();
	TArray<FString> Fields{TEXT("UMF.MaterialMaps.1"), LexToString(Catalog.bForceNanite)};
	for (const FString& Key : Keys)
	{
		Fields.Add(Key);
		for (const FVariant& Variant : Catalog.Programs.FindChecked(Key).Variants)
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

void CaptureMaterialMaps(FModPlatformProfile& Profile)
{
	Profile.MaterialMaps.Reset();
	if (!FPlatformProperties::RequiresCookedData() || !FApp::CanEverRender() || Profile.ShaderPlatform.IsEmpty() ||
	    GUsingNullRHI)
	{
		return;
	}

	auto Catalog = MakeShared<FMaterialMapCatalog, ESPMode::ThreadSafe>();
	Catalog->Platform = FDataDrivenShaderPlatformInfo::GetName(GMaxRHIShaderPlatform);
	const auto* ForceNanite = IConsoleManager::Get().FindConsoleVariable(TEXT("r.Nanite.ForceEnableMeshes"));
	Catalog->bForceNanite = ForceNanite && ForceNanite->GetInt() != 0;
	// Never load a path suggested by a Mod. Hold references to the native
	// maps while their material owners are still live on the game thread.
	for (TObjectIterator<UMaterialInterface> It; It; ++It)
	{
		if (!MaterialIR::IsTemplate(**It))
		{
			continue;
		}
		MaterialMaps::FProgram Program;
		if (MaterialMaps::CaptureProgram(**It, Program))
		{
			const FString Key = Digest(Program.Bindings);
			if (!Key.IsEmpty())
			{
				Catalog->Programs.Add(Key, MoveTemp(Program));
			}
		}
	}
	Catalog->Identity = MaterialMaps::CatalogIdentity(*Catalog);
	if (!Catalog->Identity.IsEmpty())
	{
		Profile.MaterialMaps = MoveTemp(Catalog);
	}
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
	FResourceArtifact Result;
	if (!MaterialMaps::WriteShaderMaps(*Program, Catalog.Platform, Catalog.bForceNanite, Result.Bytes, Error))
	{
		return false;
	}
	Out = MoveTemp(Result);
	return true;
}
} // namespace ModContent
