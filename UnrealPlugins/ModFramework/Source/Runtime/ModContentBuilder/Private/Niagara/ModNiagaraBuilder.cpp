// Copyright (c) 2026 Nelaric Contributors
/** @file ModNiagaraBuilder.cpp
 * @brief Binds portable system scripts to exact, installed GPU programs.
 */
#include "ModNiagaraBuilder.h"

#include "ModNiagaraExport.h"

#include "DataDrivenShaderPlatformInfo.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformMemory.h"
#include "ModDerivedData.h"
#include "Niagara/ModNiagaraProgram.h"
#include "RHI.h"
#include "Serialization/MemoryWriter.h"
#include "UObject/Package.h"
#include "UObject/UObjectHash.h"

namespace ModContent
{
struct FNiagaraMapCatalog
{
	struct FEntry
	{
		FName PackageName;
		FName AssetName;
		FString Script;
		TArray<uint8> Bindings;
		TArray<uint8> BaseHash;
		FResourceArtifact Stream;
	};

	FName Platform;
	TMap<FString, FEntry> Programs;
	FString Identity;
};

namespace NiagaraMaps
{
bool CaptureSystem(UObject& System, const TMap<FString, FString>& Scripts, FNiagaraMapCatalog& Catalog, FString& Error)
{
	// Only walk loaded objects inside this registry-approved asset.
	// The descriptor cannot cause a lookup or a load of a subobject.
	TArray<UObject*> Objects;
	GetObjectsWithOuter(&System, Objects, true, RF_Transient | RF_ClassDefaultObject, EInternalObjectFlags::Garbage);
	int32 Matched = 0;
	for (UObject* Object : Objects)
	{
		if (!IsValid(Object) ||
		    Object->GetClass()->GetClassPathName() != FTopLevelAssetPath(TEXT("/Script/Niagara.NiagaraScript")))
		{
			continue;
		}
		const FString Relative = Object->GetPathName(&System).ToLower();
		const FString* Key = Scripts.Find(Relative);
		if (!Key)
		{
			continue;
		}
		FNiagaraMapCatalog::FEntry Entry;
		NiagaraIR::FProgram Program;
		if (Catalog.Programs.Contains(*Key) || Object->GetPackage() != System.GetPackage() ||
		    !NiagaraIR::Capture(System, *Object, Entry.Bindings) || Digest(Entry.Bindings) != *Key ||
		    !NiagaraIR::Decode(Entry.Bindings, Program) || Program.Script != Relative ||
		    Program.Owner != System.GetPathName().ToLower())
		{
			Error = TEXT("Incompatible Niagara compute script or parameter layout on ") + Object->GetPathName();
			return false;
		}
		Entry.PackageName = System.GetPackage()->GetFName();
		Entry.AssetName = System.GetFName();
		Entry.Script = MoveTemp(Program.Script);
		Entry.BaseHash = MoveTemp(Program.BaseHash);
		Catalog.Programs.Add(*Key, MoveTemp(Entry));
		++Matched;
	}
	if (Matched != Scripts.Num())
	{
		Error = TEXT("Missing cooked Niagara compute scripts on ") + System.GetPathName();
		return false;
	}
	return true;
}

FString StreamIdentity(FResourceArtifact& Stream)
{
	// The raw stream contains zeros where package name indices belong.
	// Bind both the names and their exact patch locations into the key.
	TArray<uint8> Metadata;
	FMemoryWriter Writer(Metadata, true);
	Writer << Stream.Names;
	for (FRelocation& Patch : Stream.Relocations)
	{
		Writer << Patch.Offset << Patch.Index << Patch.Number;
	}
	const FString Bytes = Digest(Stream.Bytes);
	const FString Symbols = Digest(Metadata);
	if (Writer.IsError() || Bytes.IsEmpty() || Symbols.IsEmpty())
	{
		return {};
	}
	return CacheKey({TEXT("UMF.NiagaraShader.1"), Bytes, Symbols});
}
} // namespace NiagaraMaps

bool CaptureNiagaraMaps(FModPlatformProfile& Profile, const TMap<FString, TMap<FString, FString>>& Requests,
                        TConstArrayView<FSoftObjectPath> Paths, FString& Error)
{
	check(IsInGameThread());
	IConsoleManager& Console = IConsoleManager::Get();
	const IConsoleVariable* Compute = Console.FindConsoleVariable(TEXT("fx.NiagaraAllowComputeShaders"));
	const IConsoleVariable* Particles = Console.FindConsoleVariable(TEXT("fx.NiagaraAllowGPUParticles"));
	if (!GRHISupportsDrawIndirect || !Compute || !Compute->GetInt() || !Particles || !Particles->GetInt())
	{
		Error = TEXT("The active renderer cannot execute Niagara compute scripts.");
		return false;
	}
	auto Catalog = MakeShared<FNiagaraMapCatalog, ESPMode::ThreadSafe>();
	Catalog->Platform = FDataDrivenShaderPlatformInfo::GetName(GMaxRHIShaderPlatform);
	for (const FSoftObjectPath& Path : Paths)
	{
		UObject* System = Path.ResolveObject();
		const auto* Scripts = Requests.Find(Path.ToString().ToLower());
		if (!Scripts || Scripts->IsEmpty() || !IsValid(System) || System->GetOuter() != System->GetPackage() ||
		    FSoftObjectPath(System) != Path || System->GetPackage()->GetFName() != Path.GetLongPackageFName() ||
		    System->GetClass()->GetClassPathName() != FTopLevelAssetPath(TEXT("/Script/Niagara.NiagaraSystem")))
		{
			Error = TEXT("Missing or redirected host Niagara system ") + Path.ToString();
			return false;
		}
		if (!NiagaraMaps::CaptureSystem(*System, *Scripts, *Catalog, Error))
		{
			return false;
		}
	}
	Profile.NiagaraMaps = MoveTemp(Catalog);
	return true;
}

bool PrepareNiagaraStreams(FModPlatformProfile& Profile, TFunctionRef<bool()> IsCancelled, FString& Error)
{
	if (!Profile.NiagaraMaps)
	{
		return true;
	}
	auto Catalog = MakeShared<FNiagaraMapCatalog, ESPMode::ThreadSafe>(*Profile.NiagaraMaps);
	TArray<FString> Keys;
	Catalog->Programs.GetKeys(Keys);
	Keys.Sort();
	TArray<FString> Fields{TEXT("UMF.NiagaraPrograms.1"), Catalog->Platform.ToString()};
	const uint64 Limit = FMath::Min<uint64>(128ull * 1024 * 1024, FPlatformMemory::GetStats().AvailablePhysical / 8);
	uint64 Total = 0;
	for (const FString& Key : Keys)
	{
		auto& Entry = Catalog->Programs.FindChecked(Key);
		if (IsCancelled() ||
		    !NiagaraMaps::SelectCookedShaderMaps(Entry.PackageName, Entry.AssetName, Entry.Script, Entry.BaseHash,
		                                         Catalog->Platform, IsCancelled, Entry.Stream, Error))
		{
			return false;
		}
		Total += Entry.Stream.Bytes.GetAllocatedSize() + Entry.Stream.Relocations.GetAllocatedSize() +
		         Entry.Stream.Names.GetAllocatedSize();
		for (const FString& Name : Entry.Stream.Names)
		{
			Total += Name.GetAllocatedSize();
		}
		if (Total > Limit)
		{
			Error = TEXT("Niagara shader streams exceed the available memory budget.");
			return false;
		}
		const FString Identity = NiagaraMaps::StreamIdentity(Entry.Stream);
		if (Identity.IsEmpty())
		{
			Error = TEXT("Cannot authenticate the native Niagara script ") + Entry.Script;
			return false;
		}
		Fields.Add(Key);
		Fields.Add(Identity);
	}
	Catalog->Identity = CacheKey(Fields);
	if (Catalog->Identity.IsEmpty())
	{
		Error = TEXT("Cannot compute the host Niagara shader identity.");
		return false;
	}
	Profile.NiagaraMaps = MoveTemp(Catalog);
	return true;
}

void NiagaraSettings(const FModPlatformProfile& Profile, TArray<FString>& Fields)
{
	Fields.Add(Profile.RHI);
	Fields.Add(Profile.ShaderFormat);
	Fields.Add(Profile.ShaderPlatform);
	Fields.Add(Profile.FeatureLevel);
	Fields.Add(LexToString(Profile.bSharedShaderCode));
	Fields.Add(Profile.NiagaraMaps ? Profile.NiagaraMaps->Identity : FString());
}

bool BuildNiagaraProgram(const FResourceSlot& Slot, const FModPlatformProfile& Profile, FResourceArtifact& Out,
                         FString& Error)
{
	NiagaraIR::FImport Import;
	if (!NiagaraIR::ReadImport(Slot, Import) || !Profile.NiagaraMaps || Profile.NiagaraMaps->Identity.IsEmpty())
	{
		Error = TEXT("Missing compatible Niagara compute shader catalog.");
		return false;
	}
	const auto* Entry = Profile.NiagaraMaps->Programs.Find(Digest(Import.Selector));
	if (!Entry || Entry->Bindings.Num() != Import.Selector.Num() || Entry->Stream.Bytes.IsEmpty() ||
	    FMemory::Memcmp(Entry->Bindings.GetData(), Import.Selector.GetData(), Import.Selector.Num()))
	{
		Error = TEXT("No native Niagara shader matches the requested program and bindings.");
		return false;
	}
	Out = Entry->Stream;
	return true;
}
} // namespace ModContent
