// Copyright (c) 2026 Nelaric Contributors
/** @file ModShaderPrograms.cpp
 * @brief Resolves installed shader owners without loading untrusted paths.
 */
#include "ModPlatformProfile.h"

#include "Material/ModMaterialBuilder.h"
#include "Niagara/ModNiagaraBuilder.h"

#include "AssetRegistry/AssetData.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "DataDrivenShaderPlatformInfo.h"
#include "DynamicRHI.h"
#include "HAL/PlatformProperties.h"
#include "Material/ModMaterialRoots.h"
#include "Materials/Material.h"
#include "Materials/MaterialInstanceConstant.h"
#include "Misc/App.h"
#include "ModDerivedData.h"
#include "Niagara/ModNiagaraProgram.h"
#include "RHI.h"
#include "UObject/Package.h"

namespace ModContent
{
namespace ShaderPrograms
{
bool ResolveOwner(const IAssetRegistry& Registry, const TArray<FString>& Roots, const FString& Name, bool bSystem,
                  TArray<FSoftObjectPath>& Paths, FString& Error)
{
	if (!MaterialIR::IsTemplatePackage(FPackageName::ObjectPathToPackageName(Name), Roots))
	{
		Error = TEXT("The requested shader is outside the installed template roots.");
		return false;
	}
	// Restore the spelling of the installed mount before consulting
	// the registry. The portable selector itself uses lowercase names.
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
	const FAssetData Asset = Registry.GetAssetByObjectPath(FSoftObjectPath(Lookup), true);
	const bool bExpectedType =
	    bSystem ? Asset.AssetClassPath == FTopLevelAssetPath(TEXT("/Script/Niagara.NiagaraSystem"))
	            : (Asset.AssetClassPath == UMaterial::StaticClass()->GetClassPathName() ||
	               Asset.AssetClassPath == UMaterialInstanceConstant::StaticClass()->GetClassPathName());
	if (!Asset.IsValid() || !Asset.IsTopLevelAsset() || Asset.IsRedirector() || !bExpectedType ||
	    (Asset.PackageFlags & (PKG_EditorOnly | PKG_UncookedOnly | PKG_Developer | PKG_NotExternallyReferenceable)) ||
	    !Asset.GetObjectPathString().ToLower().Equals(Name, ESearchCase::CaseSensitive))
	{
		Error = TEXT("No matching cooked shader template in the host registry for ") + Name;
		return false;
	}
	Paths.Add(Asset.GetSoftObjectPath());
	return true;
}
} // namespace ShaderPrograms

bool CollectShaderRequests(const FPortableContent& Content, const FModPlatformProfile& Profile, int32& Remaining,
                           FShaderRequests& Requests, FString& Error)
{
	FShaderRequests Result;
	int32 Count = 0;
	// Count each host binding only once, even across quality levels and
	// distinct graphs. The resource key still includes the full graph.
	auto AddRequest = [&](TMap<FString, FString>& Bindings, const FString& Name, const FString& Key)
	{
		const FString* Previous = Bindings.Find(Name);
		if (Key.IsEmpty() || (Previous && *Previous != Key))
		{
			Error = TEXT("Conflicting host shader bindings for ") + Name;
			return false;
		}
		if (!Previous)
		{
			if (++Count > Remaining)
			{
				Error = TEXT("The batch exceeds the host shader request budget.");
				return false;
			}
			Bindings.Add(Name, Key);
		}
		return true;
	};
	for (const auto& Package : Content.Packages)
	{
		for (const auto& Slot : Package.Resources)
		{
			if (Slot.Kind.Equals(TEXT("Material"), ESearchCase::CaseSensitive))
			{
				auto AddMaterial = [&](const FString& Name, const FString& Key)
				{ return AddRequest(Result.Materials, Name, Key); };
				if (!VisitMaterialRequests(Slot, Profile, AddMaterial, Error))
				{
					Error = Package.PackageName + TEXT(": ") + Error;
					return false;
				}
			}
			else if (Slot.Kind.Equals(TEXT("NiagaraGPU"), ESearchCase::CaseSensitive))
			{
				NiagaraIR::FImport Import;
				if (!NiagaraIR::ReadImport(Slot, Import))
				{
					Error = TEXT("Invalid host Niagara selector in ") + Package.PackageName;
					return false;
				}
				if (!AddRequest(Result.Systems.FindOrAdd(Import.Host.Owner), Import.Host.Script,
				                Digest(Import.Selector)))
				{
					return false;
				}
			}
		}
	}
	Remaining -= Count;
	Requests = MoveTemp(Result);
	return true;
}

bool ResolveShaderPaths(const FShaderRequests& Requests, TArray<FSoftObjectPath>& Paths, FString& Error)
{
	check(IsInGameThread());
	Paths.Reset();
	if (!FPlatformProperties::RequiresCookedData() || !FApp::CanEverRender() || GUsingNullRHI || !GIsRHIInitialized)
	{
		Error = TEXT("Host shader imports require an active cooked renderer.");
		return false;
	}
	const TArray<FString> Roots = MaterialIR::TemplateRoots();
	const IAssetRegistry* Registry = IAssetRegistry::Get();
	if (!Registry)
	{
		Error = TEXT("The host asset registry is unavailable for shader template lookup.");
		return false;
	}
	for (const auto& Request : Requests.Materials)
	{
		if (!ShaderPrograms::ResolveOwner(*Registry, Roots, Request.Key, false, Paths, Error))
		{
			return false;
		}
	}
	for (const auto& Request : Requests.Systems)
	{
		if (!ShaderPrograms::ResolveOwner(*Registry, Roots, Request.Key, true, Paths, Error))
		{
			return false;
		}
	}
	return true;
}

bool CaptureShaderMaps(FModPlatformProfile& Profile, const FShaderRequests& Requests,
                       TConstArrayView<FSoftObjectPath> Paths, FString& Error)
{
	check(IsInGameThread());
	if (Paths.Num() != Requests.Materials.Num() + Requests.Systems.Num() || !GIsRHIInitialized || GUsingNullRHI ||
	    !GDynamicRHI || Profile.RHI != GDynamicRHI->GetName() || Profile.ShaderPlatform.IsEmpty() ||
	    FDataDrivenShaderPlatformInfo::GetName(GMaxRHIShaderPlatform).ToString() != Profile.ShaderPlatform)
	{
		Error = TEXT("The active renderer changed during host shader preparation.");
		return false;
	}
	return (Requests.Materials.IsEmpty() ||
	        CaptureMaterialMaps(Profile, Requests.Materials, Paths.Left(Requests.Materials.Num()), Error)) &&
	       (Requests.Systems.IsEmpty() ||
	        CaptureNiagaraMaps(Profile, Requests.Systems, Paths.Right(Requests.Systems.Num()), Error));
}

bool PrepareShaderStreams(FModPlatformProfile& Profile, TFunctionRef<bool()> IsCancelled, FString& Error)
{
	if (!Profile.MaterialMaps && !Profile.NiagaraMaps)
	{
		return true;
	}
	FModPlatformProfile Prepared(Profile);
	if (!PrepareMaterialStreams(Prepared, IsCancelled, Error) || !PrepareNiagaraStreams(Prepared, IsCancelled, Error))
	{
		return false;
	}
	Profile = MoveTemp(Prepared);
	return true;
}
} // namespace ModContent
