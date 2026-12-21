// Copyright (c) 2026 Nelaric Contributors
/** @file ModContentWriter.cpp
 * @brief Assembles an admitted graph into native packages and containers.
 * @details ModContentWriter hands unpublished streams to the artifact
 * cache. Only the caller may commit them for subsequent mounting.
 */
#include "ModContentWriter.h"

#include "Containers/ModIoStoreWriter.h"
#include "Containers/ModPakWriter.h"
#include "Font/ModFontFaceFormat.h"
#include "HAL/PlatformMemory.h"
#include "ModPortableContent.h"
#include "ModPortableDependencies.h"
#include "ModResourceGraph.h"
#include "Package/ModLegacyWriter.h"
#include "Package/ModPackageCache.h"
#include "Package/ModPackageLinker.h"
#include "Package/ModZenWriter.h"
#include "Registry/ModRegistryWriter.h"
#include "UObject/ObjectMacros.h"

namespace ModContent
{
namespace Assembly
{
/// Owns all package bytes until the forward-only container writes finish.
struct FInputs
{
	TArray<TArray<uint8>> PakStorage;
	TArray<FPakInput> PakFiles;
	TArray<FZenPackageImage> ZenPackages;
	TArray<FIoPayload> Chunks;

	void AddPakFile(FString Path, TArray<uint8>&& Bytes)
	{
		// Each byte array is heap backed. Moving its owner into PakStorage
		// preserves the allocation borrowed by the corresponding file view.
		const TArray<uint8>& Owned = PakStorage.Add_GetRef(MoveTemp(Bytes));
		PakFiles.Add(FPakInput{MoveTemp(Path), Owned});
	}

	void AddLegacy(const FString& Stem, FString HeaderPath, FNativePackage&& Package)
	{
		AddPakFile(MoveTemp(HeaderPath), MoveTemp(Package.LegacyHeader));
		AddPakFile(Stem + TEXT(".uexp"), MoveTemp(Package.LegacyExports));
		if (!Package.Bulk.IsEmpty())
		{
			AddPakFile(Stem + TEXT(".ubulk"), MoveTemp(Package.Bulk));
		}
	}

	void AddZen(const FString& Stem, FNativePackage&& Package)
	{
		if (!Package.Bulk.IsEmpty())
		{
			const FPackageId Id = FPackageId::FromName(FName(*Package.Zen.PackageName));
			FIoPayload& Bulk = Chunks.AddDefaulted_GetRef();
			Bulk.Id = CreateBulkDataIoChunkId(Id.Value(), 0, 0, EIoChunkType::BulkData);
			Bulk.RelativePath = Stem + TEXT(".ubulk");
			Bulk.Bytes = MoveTemp(Package.Bulk);
		}
		ZenPackages.Add(MoveTemp(Package.Zen));
	}
};

bool ContinueBuild(TFunctionRef<bool()> IsCancelled, FString& Error)
{
	if (IsCancelled())
	{
		Error = TEXT("Native Mod package assembly was cancelled or timed out.");
		return false;
	}
	return true;
}

// UE 5.6's split-package linker preloads the export map in index
// order. Assembly must therefore honor serialize-before-serialize
// even when the loader does not schedule the EDL dependency table.
// Creation is a separate event: a codec can require an existing outer
// while that outer still needs the codec to deserialize its payload.
bool OrderLegacyExports(FPortablePackage& Source, TFunctionRef<bool()> IsCancelled, FString& Error)
{
	const int32 Count = Source.Exports.Num();
	if (Count < 2)
	{
		return true;
	}
	struct FEvent
	{
		int32 Remaining = 0;
		TArray<int32> Users;
	};
	TArray<FEvent> Events;
	Events.SetNum(2 * Count);
	auto Require = [&](int32 Node, int32 Prerequisite)
	{
		Events[Prerequisite].Users.Add(Node);
		++Events[Node].Remaining;
	};
	for (int32 Index = 0; Index < Count; ++Index)
	{
		if (!ContinueBuild(IsCancelled, Error))
		{
			return false;
		}
		const int32 Create = Index * 2;
		Require(Create + 1, Create);
		TSet<int32> Groups[4];
		GatherDependencies(Source, Index, Groups);
		for (int32 Group = 0; Group != 4; ++Group)
		{
			for (const int32 Ref : Groups[Group])
			{
				if (Ref > 0)
				{
					Require(Create + (Group < 2), (Ref - 1) * 2 + (Group % 2 == 0));
				}
			}
		}
	}

	TArray<int32> Ready;
	for (int32 Index = 0; Index < Events.Num(); ++Index)
	{
		if (!Events[Index].Remaining)
		{
			Ready.HeapPush(Index);
		}
	}
	TArray<int32> Order;
	Order.Reserve(Count);
	TArray<int32> Indices;
	Indices.SetNumUninitialized(Count);
	while (!Ready.IsEmpty())
	{
		int32 Next;
		Ready.HeapPop(Next, EAllowShrinking::No);
		if (Next & 1)
		{
			Indices[Next / 2] = Order.Add(Next / 2) + 1;
		}
		for (const int32 User : Events[Next].Users)
		{
			if (!--Events[User].Remaining)
			{
				Ready.HeapPush(User);
			}
		}
	}
	if (Order.Num() != Count)
	{
		Error = TEXT("Cannot establish the export preload order in ") + Source.PackageName;
		return false;
	}
	Events.Empty();

	// Every local reference uses the same one-based remapping. Import
	// references are negative and have their own unchanged outer table.
	auto Remap = [&Indices](int32& Ref)
	{
		if (Ref > 0)
		{
			Ref = Indices[Ref - 1];
		}
	};
	TArray<FPortableExport> Sorted;
	Sorted.Reserve(Count);
	for (const int32 Index : Order)
	{
		FPortableExport& Object = Sorted.Add_GetRef(MoveTemp(Source.Exports[Index]));
		Remap(Object.Class);
		Remap(Object.Outer);
		Remap(Object.Super);
		Remap(Object.Template);
		for (TArray<int32>& Group : Object.Dependencies)
		{
			for (int32& Ref : Group)
			{
				Remap(Ref);
			}
		}
		for (FRelocation& Fixup : Object.Relocations)
		{
			if (Fixup.Kind == ERelocation::Object)
			{
				Remap(Fixup.Index);
			}
		}
	}
	Source.Exports = MoveTemp(Sorted);
	return true;
}

// Release consumed streams before encoding a second copy of the export
// payload. Cache hits still own the original portable resources.
void ReleaseStreams(FPortablePackage& Source)
{
	Source.Resources.Empty();
	for (FPortableExport& Export : Source.Exports)
	{
		Export.Data.Empty();
		Export.Relocations.Empty();
	}
}

bool BuildPackage(FPortablePackage& Source, const FModPlatformProfile& Profile, const FString& StagedPath,
                  TFunctionRef<bool()> IsCancelled, FNativePackage& Native, FString& Error)
{
	FLinkedPackage Linked;
	TArray<uint8> Bulk;
	if (!MaterializePackage(Source, Profile, Bulk, IsCancelled, Error) || !ContinueBuild(IsCancelled, Error) ||
	    (!Profile.bIoStore && !OrderLegacyExports(Source, IsCancelled, Error)) || !LinkPackage(Source, Linked, Error) ||
	    !ContinueBuild(IsCancelled, Error))
	{
		return false;
	}
	// LinkPackage replaces the complete output. Compact bulk headers
	// already contain offsets into this separate package stream.
	Linked.Bulk = MoveTemp(Bulk);
	ReleaseStreams(Source);
	if (Profile.bIoStore)
	{
		if (!WriteZenPackage(Linked, StagedPath, Native.Zen, Error))
		{
			return false;
		}
	}
	else if (!WriteLegacyPackage(Linked, Native.LegacyHeader, Native.LegacyExports, Error))
	{
		return false;
	}
	Native.Bulk = MoveTemp(Linked.Bulk);
	return true;
}

bool PreparePackage(FPortablePackage& Source, const FModPlatformProfile& Profile, const FString& Key,
                    const FString& StagedPath, TFunctionRef<bool()> IsCancelled, FNativePackage& Native, FString& Error)
{
	if (ReadCachedPackage(Source, Key, Profile.bIoStore, Native))
	{
		ReleaseStreams(Source);
		if (Profile.bIoStore)
		{
			// The same package may be reused under a different archive name.
			Native.Zen.RelativePath = StagedPath;
		}
		return true;
	}

	if (!BuildPackage(Source, Profile, StagedPath, IsCancelled, Native, Error) || !ContinueBuild(IsCancelled, Error))
	{
		return false;
	}
	CacheNativePackage(Source.PackageName, Key, Native);
	return true;
}

// The writers retain all input views until their final index is complete.
// Leave room for the game's working set and the next package's temporary
// build buffers. Hosts that cannot report free memory use the IR ceiling.
int64 InputBudget(bool bIoStore)
{
	const uint64 Available = FPlatformMemory::GetStats().AvailablePhysical;
	const uint64 Limit = bIoStore ? 64ull * MaxSectionSize : MaxSectionSize;
	return int64(FMath::Min<uint64>(Available ? Available / 2 : MaxSectionSize, Limit));
}

int64 NativeSize(const FNativePackage& Package)
{
	return int64(Package.LegacyHeader.Num()) + Package.LegacyExports.Num() + Package.Bulk.Num() +
	       Package.Zen.Bytes.Num() + Package.Zen.ImportedPackages.NumBytes() + Package.Zen.ShaderMapHashes.NumBytes() +
	       Package.Zen.SoftReferences.NumBytes();
}

bool PlanFiles(FPortableContent& Content, const FModPlatformProfile& Profile, const FString& PluginRoot,
               TConstArrayView<FString> Keys, TFunctionRef<bool()> IsCancelled, FInputs& Inputs, FString& Error)
{
	// Build the registry from the complete admitted graph, independent of
	// which packages need specialization and which reuse cached output.
	TArray<uint8> Registry;
	if (!WriteAssetRegistry(Content, Registry, Error))
	{
		return false;
	}
	int64 Remaining = InputBudget(Profile.bIoStore) - Registry.Num();
	Inputs.AddPakFile(TEXT("AssetRegistry.bin"), MoveTemp(Registry));

	// File-backed fonts are read through the platform file even for
	// IoStore. Collect them before package cache hits release the slots.
	if (!FontFace::VisitFiles(
	        Content,
	        [&](FString Path, TConstArrayView<uint8> File)
	        {
		        if (!ContinueBuild(IsCancelled, Error))
		        {
			        return false;
		        }
		        Remaining -= File.Num();
		        if (Remaining < 0)
		        {
			        Error = TEXT("External fonts exceed the available package memory budget.");
			        return false;
		        }
		        Inputs.AddPakFile(MoveTemp(Path), TArray<uint8>(File));
		        return true;
	        },
	        Error))
	{
		return false;
	}

	const int32 RootLength = Content.PluginName.Len() + 2; // /Mod_<guid>/
	for (int32 Index = 0; Index < Content.Packages.Num(); ++Index)
	{
		if (!ContinueBuild(IsCancelled, Error))
		{
			return false;
		}
		FPortablePackage& Source = Content.Packages[Index];
		const FString Stem = TEXT("Content/") + Source.PackageName.Mid(RootLength);
		const bool bMap = (Source.PackageFlags & PKG_ContainsMap) != 0;
		FString HeaderPath = Stem + (bMap ? TEXT(".umap") : TEXT(".uasset"));
		const FString StagedPath = PluginRoot / HeaderPath;
		if (!IsSafePath(StagedPath) || Keys[Index].Len() != 64)
		{
			Error = TEXT("Invalid staged path or build key for ") + Source.PackageName;
			return false;
		}
		FNativePackage Native;
		if (!PreparePackage(Source, Profile, Keys[Index], StagedPath, IsCancelled, Native, Error))
		{
			return false;
		}

		Remaining -= NativeSize(Native);
		if (Remaining < 0)
		{
			Error = TEXT("Native Mod package inputs exceed the available memory or container size limit.");
			return false;
		}
		if (Profile.bIoStore)
		{
			Inputs.AddZen(PluginRoot / Stem, MoveTemp(Native));
		}
		else
		{
			Inputs.AddLegacy(Stem, MoveTemp(HeaderPath), MoveTemp(Native));
		}
	}
	return true;
}
} // namespace Assembly

FContentWriterIdentity GetContentWriterIdentity(bool bIoStore)
{
	if (bIoStore)
	{
		return {TEXT(UMF_ZEN_PACKAGE_WRITER), TEXT(UMF_IOSTORE_WRITER)};
	}
	return {TEXT(UMF_LEGACY_PACKAGE_WRITER), TEXT(UMF_PAK_WRITER)};
}

bool WriteContent(FPortableContent& Content, const FModPlatformProfile& Profile, const FString& ProjectName,
                  TConstArrayView<FString> PackageKeys, FArchive& Pak, FArchive* Toc, FArchive* Data,
                  TFunctionRef<bool()> IsCancelled, FString& Error)
{
	if ((Toc != nullptr) != Profile.bIoStore || (Data != nullptr) != Profile.bIoStore || Toc == &Pak || Data == &Pak ||
	    (Toc && Toc == Data))
	{
		Error = TEXT("The native container outputs disagree with the host content backend.");
		return false;
	}
	if (Content.Packages.IsEmpty() || Content.Packages.Num() != PackageKeys.Num() || Content.ContractDigest.IsEmpty() ||
	    !Content.ContractDigest.Equals(Profile.ContractDigest, ESearchCase::CaseSensitive) ||
	    ProjectName.Contains(TEXT("/")) || !IsSafePath(ProjectName))
	{
		Error = TEXT("The portable Mod, host contract, package keys or project name are inconsistent.");
		return false;
	}

	const FString PluginRoot = ProjectName + TEXT("/Plugins/") + Content.PluginName;
	Assembly::FInputs Inputs;
	if (!Assembly::ContinueBuild(IsCancelled, Error) ||
	    !Assembly::PlanFiles(Content, Profile, PluginRoot, PackageKeys, IsCancelled, Inputs, Error) ||
	    !Assembly::ContinueBuild(IsCancelled, Error) || !WriteModPak(Pak, PluginRoot, Inputs.PakFiles, Error))
	{
		return false;
	}
	if (Profile.bIoStore && (!Assembly::ContinueBuild(IsCancelled, Error) ||
	                         !WriteIoStore(Content.PluginName, Inputs.ZenPackages, Inputs.Chunks, *Toc, *Data, Error)))
	{
		return false;
	}
	return Assembly::ContinueBuild(IsCancelled, Error);
}
} // namespace ModContent
