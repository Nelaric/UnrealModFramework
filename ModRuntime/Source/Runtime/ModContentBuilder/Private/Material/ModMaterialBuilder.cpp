// Copyright (c) 2026 Nelaric Contributors
/** @file ModMaterialBuilder.cpp
 * @brief Selects a trusted renderer permutation on the game thread.
 */
#include "ModMaterialBuilder.h"

#include "ModMaterialShaderMap.h"
#include "ModPlatformProfile.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "DataDrivenShaderPlatformInfo.h"
#include "DynamicRHI.h"
#include "HAL/PlatformMemory.h"
#include "HAL/PlatformProperties.h"
#include "Material/ModMaterialProgram.h"
#include "Material/ModMaterialRoots.h"
#include "Misc/App.h"
#include "ModDerivedData.h"
#include "RHI.h"
#include "Serialization/MemoryReader.h"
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

bool CollectMaterialRequests(const FPortableContent& Content, int32& Remaining, TMap<FString, FString>& Requests,
                             FString& Error)
{
	Requests.Reset();
	for (const auto& Package : Content.Packages)
	{
		for (const auto& Slot : Package.Resources)
		{
			if (!Slot.Kind.Equals(TEXT("Material"), ESearchCase::CaseSensitive))
			{
				continue;
			}
			// The only parsed part of a program is its bounded selector.
			// Retain the full digest for comparison against local bindings.
			FMemoryReader Reader(Slot.Input, true);
			Reader.ArMaxSerializeSize = NAME_SIZE;
			uint8 StaticInstance = 0;
			FString Owner;
			Reader << StaticInstance << Owner;
			if (Reader.IsError() || StaticInstance > 1 || Owner.IsEmpty() || FCString::Strlen(*Owner) != Owner.Len() ||
			    Owner.Len() >= NAME_SIZE || Owner.Contains(TEXT(":")) || !Owner.Contains(TEXT(".")) ||
			    !Owner.ToLower().Equals(Owner, ESearchCase::CaseSensitive) ||
			    Slot.Version != MaterialIR::ProgramVersion || Slot.Input.Num() > MaterialIR::MaxProgramSize ||
			    !Slot.Dependencies.IsEmpty())
			{
				Error = TEXT("Invalid host material selector in ") + Package.PackageName;
				return false;
			}
			const FString Key = Digest(Slot.Input);
			const FString* Previous = Requests.Find(Owner);
			if (Key.IsEmpty() || (Previous && *Previous != Key))
			{
				Error = TEXT("Conflicting host material program bindings for ") + Owner;
				return false;
			}
			if (!Previous)
			{
				if (Requests.Num() >= Remaining)
				{
					Error = TEXT("The batch exceeds the host material request budget.");
					return false;
				}
				Requests.Add(MoveTemp(Owner), Key);
			}
		}
	}
	Remaining -= Requests.Num();
	return true;
}

bool ResolveMaterialPaths(const TMap<FString, FString>& Requests, TArray<FSoftObjectPath>& Paths, FString& Error)
{
	check(IsInGameThread());
	Paths.Reset();
	if (!FPlatformProperties::RequiresCookedData() || !FApp::CanEverRender() || GUsingNullRHI || !GIsRHIInitialized)
	{
		Error = TEXT("Material imports require an active cooked renderer.");
		return false;
	}
	const TArray<FString> Roots = MaterialIR::TemplateRoots();
	const IAssetRegistry* Registry = IAssetRegistry::Get();
	if (!Registry)
	{
		Error = TEXT("The host asset registry is unavailable for shader template lookup.");
		return false;
	}
	for (const auto& Request : Requests)
	{
		const FString& Name = Request.Key;
		if (!MaterialIR::IsTemplatePackage(FPackageName::ObjectPathToPackageName(Name), Roots))
		{
			Error = TEXT("The requested material is outside the installed template roots.");
			return false;
		}
		// Canonical lowercase names can cross platforms with different
		// display case rules. Validate the installed mount spelling.
		FString Lookup = Name;
		for (const FString& Root : Roots)
		{
			if (Name.StartsWith(Root + TEXT("/"), ESearchCase::IgnoreCase))
			{
				Lookup = Root + Name.Mid(Root.Len());
				break;
			}
		}
		if (!FPackageName::IsValidObjectPath(Lookup))
		{
			Error = TEXT("Invalid host shader template name.");
			return false;
		}
		const FAssetData Asset = Registry->GetAssetByObjectPath(FSoftObjectPath(Lookup), true);
		if (!Asset.IsValid() || !Asset.IsTopLevelAsset() || Asset.IsRedirector() ||
		    (Asset.PackageFlags &
		     (PKG_EditorOnly | PKG_UncookedOnly | PKG_Developer | PKG_NotExternallyReferenceable)) ||
		    (Asset.AssetClassPath != UMaterial::StaticClass()->GetClassPathName() &&
		     Asset.AssetClassPath != UMaterialInstanceConstant::StaticClass()->GetClassPathName()) ||
		    !Asset.GetObjectPathString().ToLower().Equals(Name, ESearchCase::CaseSensitive))
		{
			Error = TEXT("No matching cooked material in the host registry for ") + Name;
			return false;
		}
		// Only registry-owned paths can enter the native streamable manager.
		Paths.Add(Asset.GetSoftObjectPath());
	}
	return true;
}

bool CaptureMaterialMaps(FModPlatformProfile& Profile, const TMap<FString, FString>& Requests,
                         TConstArrayView<FSoftObjectPath> Paths, FString& Error)
{
	check(IsInGameThread());
	if (Paths.Num() != Requests.Num() || !GIsRHIInitialized || GUsingNullRHI || !GDynamicRHI ||
	    Profile.RHI != GDynamicRHI->GetName() || Profile.ShaderPlatform.IsEmpty() ||
	    FDataDrivenShaderPlatformInfo::GetName(GMaxRHIShaderPlatform).ToString() != Profile.ShaderPlatform)
	{
		Error = TEXT("The active renderer changed during host material preparation.");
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
