// Copyright (c) 2026 Nelaric Contributors
/** @file ModShaderPrograms.cpp
 * @brief Resolves installed shader owners without loading untrusted paths.
 */
#include "ModPlatformProfile.h"

#include "Material/ModMaterialBuilder.h"
#include "Niagara/ModNiagaraBuilder.h"

#include "AssetRegistry/AssetRegistryModule.h"
#include "DataDrivenShaderPlatformInfo.h"
#include "DynamicRHI.h"
#include "HAL/PlatformProperties.h"
#include "Material/ModMaterialProgram.h"
#include "Material/ModMaterialRoots.h"
#include "Misc/App.h"
#include "ModDerivedData.h"
#include "Niagara/ModNiagaraProgram.h"
#include "RHI.h"
#include "Serialization/MemoryReader.h"
#include "UObject/Package.h"

namespace ModContent
{
namespace ShaderPrograms
{
bool MaterialOwner(const FResourceSlot& Slot, FString& Owner)
{
	if (Slot.Version != MaterialIR::ProgramVersion || Slot.Input.IsEmpty() ||
	    Slot.Input.Num() > MaterialIR::MaxProgramSize || !Slot.Dependencies.IsEmpty())
	{
		return false;
	}
	FMemoryReader Reader(Slot.Input, true);
	Reader.ArMaxSerializeSize = NAME_SIZE;
	uint8 StaticInstance = 0;
	Reader << StaticInstance << Owner;
	return !Reader.IsError() && StaticInstance <= 1 && !Owner.IsEmpty() && FCString::Strlen(*Owner) == Owner.Len() &&
	       Owner.Len() < NAME_SIZE && !Owner.Contains(TEXT(":")) && Owner.Contains(TEXT(".")) &&
	       Owner.ToLower().Equals(Owner, ESearchCase::CaseSensitive);
}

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

bool CollectShaderRequests(const FPortableContent& Content, int32& Remaining, FShaderRequests& Requests, FString& Error)
{
	FShaderRequests Result;
	int32 Count = 0;
	for (const auto& Package : Content.Packages)
	{
		for (const auto& Slot : Package.Resources)
		{
			TMap<FString, FString>* Bindings = nullptr;
			FString Name;
			if (Slot.Kind.Equals(TEXT("Material"), ESearchCase::CaseSensitive))
			{
				if (!ShaderPrograms::MaterialOwner(Slot, Name))
				{
					Error = TEXT("Invalid host material selector in ") + Package.PackageName;
					return false;
				}
				Bindings = &Result.Materials;
			}
			else if (Slot.Kind.Equals(TEXT("NiagaraGPU"), ESearchCase::CaseSensitive))
			{
				NiagaraIR::FProgram Program;
				if (Slot.Version != 1 || !Slot.Dependencies.IsEmpty() || !NiagaraIR::Decode(Slot.Input, Program))
				{
					Error = TEXT("Invalid host Niagara selector in ") + Package.PackageName;
					return false;
				}
				Bindings = &Result.Systems.FindOrAdd(Program.Owner);
				Name = MoveTemp(Program.Script);
			}
			else
			{
				continue;
			}
			// Multiple scripts can belong to the same system. Charge each
			// distinct shader request but only stream its owner once.
			const FString Key = Digest(Slot.Input);
			const FString* Previous = Bindings->Find(Name);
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
				Bindings->Add(MoveTemp(Name), Key);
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
