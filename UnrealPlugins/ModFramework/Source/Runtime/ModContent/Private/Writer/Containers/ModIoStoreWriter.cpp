// Copyright (c) 2026 Nelaric Contributors
/** @file ModIoStoreWriter.cpp
 * @brief Encodes UE 5.6 container metadata and streams uncompressed chunks.
 * @details Directory and TOC layouts are serialized explicitly so the
 * runtime depends only on Core's public chunk and package identities.
 */
#include "Containers/ModIoStoreWriter.h"

#include "Algo/BinarySearch.h"
#include "Algo/Unique.h"
#include "IO/IoContainerHeader.h"
#include "IO/IoDispatcher.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "ModPortableContent.h"
#include "Serialization/MemoryWriter.h"

namespace ModContent
{
namespace IoStoreWriter
{
// One indexed, unsigned partition. The host validates its signing policy
// separately. TOC version 8 includes hash seeds and overflow rows.
constexpr uint8 TocVersion = 8;
constexpr int32 TocHeaderSize = 144;
constexpr int32 BlockRecordSize = 12;
constexpr int32 BlockSize = 64 * 1024;
constexpr int32 MaxChunks = 262144;
constexpr int32 MaxHeaderSize = 32 * 1024 * 1024;
constexpr int32 MaxIndexSize = 64 * 1024 * 1024;
constexpr uint64 MaxDataSize = 64ull * 1024 * 1024 * 1024;

/// Package store order is independent of the order of physical chunks.
struct FPackage
{
	FPackageId Id;
	const FZenPackageImage* Image;
};

/// A borrowed payload with separate virtual and physical byte addresses.
struct FChunk
{
	FIoChunkId Id;
	TConstArrayView<uint8> Bytes;
	const FString* Path;
	uint64 VirtualOffset = 0;
	uint64 DiskOffset = 0;

	bool IsMapped() const
	{
		return Id.GetChunkType() == EIoChunkType::MemoryMappedBulkData;
	}
};

/// Owns container metadata until all borrowed views have been streamed.
struct FLayout
{
	FIoContainerId ContainerId;
	TArray<uint8> Header;
	TArray<FChunk> Chunks;
	// Rows maps TOC row numbers to the original physical chunk indices.
	TArray<int32> Rows;
	TArray<int32> Seeds;
	TArray<int32> Overflow;
	TArray<uint8> Directory;
	uint64 DataSize = 0;
	uint32 BlockCount = 0;
};

// Each native store array is addressed from the start of its own
// eight-byte descriptor. Patching the reserved table keeps payloads
// contiguous even when earlier packages import a different number of IDs.
void BeginArray(FMemoryWriter& Store, int32 Slot, uint32 Count)
{
	const int64 Position = int64(Slot) * 8;
	const int64 End = Store.TotalSize();
	uint32 RelativeOffset = Count == 0 ? 0 : static_cast<uint32>(End - Position);
	Store.Seek(Position);
	Store << Count << RelativeOffset;
	Store.Seek(End);
}

bool WritePackageStore(TConstArrayView<FPackage> Packages, FLayout& Layout, FString& Error)
{
	// Bound both the package store and the soft-reference lookup before
	// allocating. A soft reference can add an ID and a four-byte index.
	int64 MaxBytes = 128 + 24ll * Packages.Num();
	int64 SoftCount = 0;
	for (const FPackage& Package : Packages)
	{
		const FZenPackageImage& Image = *Package.Image;
		MaxBytes += 8ll * Image.ImportedPackages.Num() + 20ll * Image.ShaderMapHashes.Num();
		SoftCount += Image.SoftReferences.Num();
	}
	if (SoftCount > 0)
	{
		MaxBytes += 8ll * Packages.Num() + 12ll * SoftCount;
	}
	if (MaxBytes > MaxHeaderSize)
	{
		Error = TEXT("The IoStore package store exceeds the Mod container header limit.");
		return false;
	}

	FIoContainerHeader Header;
	Header.ContainerId = Layout.ContainerId;
	Header.PackageIds.Reserve(Packages.Num());
	Header.StoreEntries.AddZeroed(16 * Packages.Num());
	FMemoryWriter Store(Header.StoreEntries, true);
	auto& Soft = Header.SoftPackageReferences;
	Soft.PackageIds.Reserve(static_cast<int32>(SoftCount));
	// Emit IDs before shader hashes so every uint64 array is aligned.
	for (int32 Index = 0; Index < Packages.Num(); ++Index)
	{
		const FPackage& Package = Packages[Index];
		Header.PackageIds.Add(Package.Id);
		BeginArray(Store, 2 * Index, Package.Image->ImportedPackages.Num());
		for (FPackageId Import : Package.Image->ImportedPackages)
		{
			if (!Import.IsValid() || Import == Package.Id)
			{
				Error = TEXT("Invalid package store import in ") + Package.Image->PackageName;
				return false;
			}
			Store << Import;
		}
		Soft.PackageIds.Append(Package.Image->SoftReferences);
	}
	for (int32 Index = 0; Index < Packages.Num(); ++Index)
	{
		const TArray<FSHAHash>& Hashes = Packages[Index].Image->ShaderMapHashes;
		BeginArray(Store, 2 * Index + 1, Hashes.Num());
		for (FSHAHash Hash : Hashes)
		{
			Store << Hash;
		}
	}

	if (!Soft.PackageIds.IsEmpty())
	{
		Soft.bContainsSoftPackageReferences = true;
		Soft.PackageIds.Sort();
		Soft.PackageIds.SetNum(Algo::Unique(Soft.PackageIds), EAllowShrinking::No);
		Soft.PackageIndices.AddZeroed(8 * Packages.Num());
		FMemoryWriter Indices(Soft.PackageIndices, true);
		for (int32 Index = 0; Index < Packages.Num(); ++Index)
		{
			const TArray<FPackageId>& References = Packages[Index].Image->SoftReferences;
			BeginArray(Indices, Index, References.Num());
			for (FPackageId Reference : References)
			{
				if (!Reference.IsValid())
				{
					Error = TEXT("Invalid IoStore soft reference in ") + Packages[Index].Image->PackageName;
					return false;
				}
				int32 ReferenceIndex = Algo::BinarySearch(Soft.PackageIds, Reference);
				Indices << ReferenceIndex;
			}
		}
	}

	// The public Core serializer owns the versioned envelope, including
	// the empty redirects name batch and the soft-reference byte range.
	FMemoryWriter Writer(Layout.Header, true);
	Writer << Header;
	if (Writer.IsError() || Layout.Header.IsEmpty() || Layout.Header.Num() > MaxHeaderSize)
	{
		Error = TEXT("Could not serialize the IoStore container header.");
		return false;
	}
	Layout.Chunks.Add({CreateContainerHeaderChunkId(Layout.ContainerId), Layout.Header, nullptr});
	return true;
}

bool IsResourcePath(const FString& Path, const FString& ContentRoot, EIoChunkType Type)
{
	if (!IsSafePath(Path) || !Path.StartsWith(ContentRoot, ESearchCase::CaseSensitive))
	{
		return false;
	}
	const FString Extension = FPaths::GetExtension(Path);
	if (IsBulkDataType(Type))
	{
		return Extension == TEXT("ubulk") || Extension == TEXT("uptnl");
	}
	return Extension == TEXT("ushaderbytecode") || Extension == TEXT("ushadercode") || Extension == TEXT("metalmap") ||
	       Extension == TEXT("metallib");
}

bool CollectChunks(const FString& PluginName, TConstArrayView<FZenPackageImage> Packages,
                   TConstArrayView<FIoPayload> Payloads, FLayout& Layout, FString& Error)
{
	FGuid PluginId;
	int32 Separator = INDEX_NONE;
	if (Packages.IsEmpty() || int64(Packages.Num()) + Payloads.Num() + 1 > MaxChunks || PluginName.Len() != 36 ||
	    !FGuid::ParseExact(PluginName.Mid(4), EGuidFormats::Digits, PluginId) || !PluginId.IsValid() ||
	    !PluginName.Equals(TEXT("Mod_") + PluginId.ToString(EGuidFormats::DigitsLower), ESearchCase::CaseSensitive) ||
	    Packages[0].RelativePath.Len() > 512 || !Packages[0].RelativePath.FindChar(TEXT('/'), Separator) ||
	    Separator <= 0)
	{
		Error = TEXT("Invalid IoStore plugin root or chunk count.");
		return false;
	}
	const FString ContentRoot =
	    Packages[0].RelativePath.Left(Separator) + TEXT("/Plugins/") + PluginName + TEXT("/Content/");
	const FString Root = TEXT("/") + PluginName + TEXT("/");
	TArray<FPackage> Store;
	Store.Reserve(Packages.Num());
	TSet<FPackageId> PackageIds;
	Layout.Chunks.Reserve(Packages.Num() + Payloads.Num() + 1);
	for (const FZenPackageImage& Package : Packages)
	{
		const FString& Path = Package.RelativePath;
		if (!IsSafePath(Path) || !Path.StartsWith(ContentRoot, ESearchCase::CaseSensitive) ||
		    !(Path.EndsWith(TEXT(".uasset")) || Path.EndsWith(TEXT(".umap"))) ||
		    !Package.PackageName.Equals(Root + FPaths::ChangeExtension(Path.Mid(ContentRoot.Len()), TEXT("")),
		                                ESearchCase::CaseSensitive) ||
		    !FPackageName::IsValidTextForLongPackageName(Package.PackageName))
		{
			Error = TEXT("The Zen package identity does not match its staged path.");
			return false;
		}
		const FPackageId Id = FPackageId::FromName(FName(*Package.PackageName));
		if (!Id.IsValid() || PackageIds.Contains(Id))
		{
			Error = TEXT("Duplicate or invalid Zen package ID for ") + Package.PackageName;
			return false;
		}
		PackageIds.Add(Id);
		Store.Add({Id, &Package});
		Layout.Chunks.Add({CreatePackageDataChunkId(Id), Package.Bytes, &Path});
	}

	for (const FIoPayload& Payload : Payloads)
	{
		const EIoChunkType Type = Payload.Id.GetChunkType();
		if (IsBulkDataType(Type))
		{
			// A bulk ID must belong to one of this container's package
			// exports. Byte ten selects the cooked bulk data group.
			uint64 Owner;
			FMemory::Memcpy(&Owner, Payload.Id.GetData(), sizeof(Owner));
			if (!PackageIds.Contains(FPackageId::FromValue(Owner)) ||
			    Payload.Id != CreateBulkDataIoChunkId(Owner, 0, Payload.Id.GetData()[10], Type))
			{
				Error = TEXT("The IoStore bulk data chunk has no owning Zen package.");
				return false;
			}
		}
		else if (Type != EIoChunkType::ShaderCode && Type != EIoChunkType::ShaderCodeLibrary)
		{
			Error = TEXT("Only bulk data and shader chunks may accompany Zen package images.");
			return false;
		}
		const FString& Path = Payload.RelativePath;
		if (!Path.IsEmpty() && !IsResourcePath(Path, ContentRoot, Type))
		{
			Error = TEXT("Invalid IoStore resource path.");
			return false;
		}
		Layout.Chunks.Add({Payload.Id, Payload.Bytes, Path.IsEmpty() ? nullptr : &Path});
	}
	Layout.ContainerId = FIoContainerId::FromName(FName(*PluginName));
	Store.Sort([](const FPackage& A, const FPackage& B) { return A.Id < B.Id; });
	return WritePackageStore(Store, Layout, Error);
}

// The dispatcher uses 64-bit FNV-1 over the twelve wire bytes. A
// secondary seed replaces the offset basis rather than extending it.
int32 HashSlot(const FIoChunkId& Id, int32 Seed, int32 Count)
{
	uint64 Value = Seed == 0 ? 0xcbf29ce484222325ull : static_cast<uint64>(Seed);
	for (uint32 Byte = 0; Byte < Id.GetSize(); ++Byte)
	{
		Value = (Value * 0x100000001b3ull) ^ Id.GetData()[Byte];
	}
	return static_cast<int32>(Value % static_cast<uint64>(Count));
}

/// Linked lists keep the workspace linear even for a single crowded bucket.
struct FBucket
{
	int32 Index = 0;
	int32 First = INDEX_NONE;
	int32 Count = 0;
};

// A positive seed maps every member of a bucket to a different free
// row. Roll back tentative placements on both kinds of collision.
void PlaceBucket(FLayout& Layout, const FBucket& Bucket, TConstArrayView<int32> Next, int32& Budget)
{
	const int32 Count = Layout.Chunks.Num();
	for (uint32 Attempt = 1; Attempt <= 256 && Budget >= Bucket.Count; ++Attempt)
	{
		Budget -= Bucket.Count;
		const int32 Seed = static_cast<int32>((Attempt * 0x9e3779b9u) & 0x7fffffffu);
		int32 Item = Bucket.First;
		for (; Item != INDEX_NONE; Item = Next[Item])
		{
			const int32 Row = HashSlot(Layout.Chunks[Item].Id, Seed, Count);
			if (Layout.Rows[Row] != INDEX_NONE)
			{
				break;
			}
			Layout.Rows[Row] = Item;
		}
		if (Item == INDEX_NONE)
		{
			Layout.Seeds[Bucket.Index] = Seed;
			return;
		}
		for (int32 Undo = Bucket.First; Undo != Item; Undo = Next[Undo])
		{
			Layout.Rows[HashSlot(Layout.Chunks[Undo].Id, Seed, Count)] = INDEX_NONE;
		}
	}
}

// Keep the UCAS and its block table in virtual offset order. Only the
// chunk IDs, extents, metadata and directory references use TOC rows.
bool BuildHashIndex(FLayout& Layout)
{
	const int32 Count = Layout.Chunks.Num();
	if (Count <= 0 || Count > MaxChunks)
	{
		return false;
	}
	// An odd modulus also mixes the high bits for power-of-two chunk
	// counts. Tiny containers can still use one direct slot per bucket.
	const int32 SeedCount = FMath::Max(5, (Count / 2) | 1);
	TArray<FBucket> Buckets;
	Buckets.SetNum(SeedCount);
	TArray<int32> Next;
	Next.SetNumUninitialized(Count);
	for (int32 Item = Count - 1; Item >= 0; --Item)
	{
		const int32 Index = HashSlot(Layout.Chunks[Item].Id, 0, SeedCount);
		FBucket& Bucket = Buckets[Index];
		Bucket.Index = Index;
		Next[Item] = Bucket.First;
		Bucket.First = Item;
		++Bucket.Count;
	}
	Buckets.Sort([](const FBucket& A, const FBucket& B)
	             { return A.Count == B.Count ? A.Index < B.Index : A.Count > B.Count; });

	Layout.Rows.Init(INDEX_NONE, Count);
	Layout.Seeds.Init(0, SeedCount);
	// Spend at most a fixed number of hash probes per input on average.
	// Adversarial IDs can make a perfect placement mathematically impossible.
	int32 Budget = 64 * Count + 1024;
	for (const FBucket& Bucket : Buckets)
	{
		if (Bucket.Count <= 1)
		{
			break;
		}
		PlaceBucket(Layout, Bucket, Next, Budget);
	}

	int32 FreeRow = 0;
	for (const FBucket& Bucket : Buckets)
	{
		if (Bucket.Count == 0)
		{
			break;
		}
		int32& Seed = Layout.Seeds[Bucket.Index];
		if (Seed != 0)
		{
			continue;
		}
		// A negative seed encodes a direct row or, beyond the last row,
		// the start of this bucket's entries in the overflow table.
		const bool bOverflow = Bucket.Count > 1;
		if (bOverflow)
		{
			Seed = -1 - Count - Layout.Overflow.Num();
		}
		for (int32 Item = Bucket.First; Item != INDEX_NONE; Item = Next[Item])
		{
			while (FreeRow < Count && Layout.Rows[FreeRow] != INDEX_NONE)
			{
				++FreeRow;
			}
			if (FreeRow >= Count)
			{
				return false;
			}
			if (bOverflow)
			{
				Layout.Overflow.Add(FreeRow);
			}
			else
			{
				Seed = -1 - FreeRow;
			}
			Layout.Rows[FreeRow++] = Item;
		}
	}
	return true;
}

// Replay the dispatcher's slot selection before publishing. Inverting
// the permutation also gives the directory writer each file's user data.
bool ResolveRows(const FLayout& Layout, TArray<int32>& RowByChunk)
{
	const int32 Count = Layout.Chunks.Num();
	if (Count <= 0 || Layout.Rows.Num() != Count || Layout.Seeds.IsEmpty())
	{
		return false;
	}
	RowByChunk.Init(INDEX_NONE, Count);
	int32 OverflowIndex = 0;
	int32 PreviousSeed = 0;
	for (int32 Row = 0; Row < Count; ++Row)
	{
		const int32 Chunk = Layout.Rows[Row];
		if (!Layout.Chunks.IsValidIndex(Chunk) || RowByChunk[Chunk] != INDEX_NONE)
		{
			return false;
		}
		const FIoChunkId& Id = Layout.Chunks[Chunk].Id;
		const int32 Seed = Layout.Seeds[HashSlot(Id, 0, Layout.Seeds.Num())];
		if (Seed == 0 || Seed == MIN_int32)
		{
			return false;
		}
		const int32 Slot = Seed < 0 ? -1 - Seed : HashSlot(Id, Seed, Count);
		if (Slot >= Count)
		{
			if (!Layout.Overflow.IsValidIndex(OverflowIndex) || Layout.Overflow[OverflowIndex] != Row ||
			    (PreviousSeed != Seed && Slot - Count != OverflowIndex))
			{
				return false;
			}
			PreviousSeed = Seed;
			++OverflowIndex;
		}
		else if (Slot != Row)
		{
			return false;
		}
		RowByChunk[Chunk] = Row;
	}
	return OverflowIndex == Layout.Overflow.Num();
}

/// Directory zero is the mount root. Missing links use INDEX_NONE.
struct FDirectory
{
	int32 Name = INDEX_NONE;
	int32 Child = INDEX_NONE;
	int32 Sibling = INDEX_NONE;
	int32 File = INDEX_NONE;
};

/// Directory user data is a TOC row, never a physical byte offset.
struct FFile
{
	int32 Name;
	int32 Next;
	int32 Chunk;
};

bool BuildDirectory(FLayout& Layout, FString& Error)
{
	TArray<int32> RowByChunk;
	if (!BuildHashIndex(Layout) || !ResolveRows(Layout, RowByChunk))
	{
		Error = TEXT("The IoStore chunk index does not resolve all TOC rows.");
		return false;
	}
	TArray<FDirectory> Directories;
	Directories.AddDefaulted();
	TArray<FFile> Files;
	TArray<FString> Names;
	// One lookup space prevents a file and a child directory sharing a
	// name. Fold case for lookup while preserving exact filename spelling.
	TMap<TPair<int32, FString>, int32> Nodes;
	int64 IndexBudget = 64;
	for (int32 Index = 0; Index < Layout.Chunks.Num(); ++Index)
	{
		const FString* Path = Layout.Chunks[Index].Path;
		if (!Path)
		{
			continue;
		}
		TArray<FString> Components;
		Path->ParseIntoArray(Components, TEXT("/"), false);
		int32 Parent = 0;
		for (int32 Part = 0; Part < Components.Num(); ++Part)
		{
			const FString& Name = Components[Part];
			const bool bFile = Part == Components.Num() - 1;
			TPair<int32, FString> Key(Parent, Name.ToLower());
			if (const int32* Existing = Nodes.Find(Key))
			{
				if (bFile || *Existing == INDEX_NONE ||
				    !Names[Directories[*Existing].Name].Equals(Name, ESearchCase::CaseSensitive))
				{
					Error = TEXT("Conflicting IoStore directory entries for ") + *Path;
					return false;
				}
				Parent = *Existing;
				continue;
			}
			// Worst case is a 16-byte node plus a length-prefixed UTF-16
			// string. Bound the temporary lookup table separately.
			IndexBudget += 20 + 2 * (Name.Len() + 1);
			if (IndexBudget > MaxIndexSize || Nodes.Num() >= 2 * MaxChunks)
			{
				Error = TEXT("The Mod's IoStore directory exceeds the index limit.");
				return false;
			}
			const int32 NameIndex = Names.Add(Name);
			if (bFile)
			{
				const int32 File = Files.Add({NameIndex, Directories[Parent].File, RowByChunk[Index]});
				Directories[Parent].File = File;
				Nodes.Add(MoveTemp(Key), INDEX_NONE);
			}
			else
			{
				const int32 Child = Directories.Add({NameIndex, INDEX_NONE, Directories[Parent].Child, INDEX_NONE});
				Directories[Parent].Child = Child;
				Nodes.Add(MoveTemp(Key), Child);
				Parent = Child;
			}
		}
	}

	FString MountPoint = TEXT("../../../");
	FMemoryWriter Writer(Layout.Directory, true);
	int32 DirectoryCount = Directories.Num();
	Writer << MountPoint << DirectoryCount;
	for (FDirectory& Dir : Directories)
	{
		Writer << Dir.Name << Dir.Child << Dir.Sibling << Dir.File;
	}
	int32 FileCount = Files.Num();
	Writer << FileCount;
	for (FFile& File : Files)
	{
		Writer << File.Name << File.Next << File.Chunk;
	}
	Writer << Names;
	if (Writer.IsError())
	{
		Error = TEXT("Could not serialize the IoStore directory index.");
		return false;
	}
	return true;
}

bool PlanData(FLayout& Layout, FString& Error)
{
	Layout.Chunks.Sort([](const FChunk& A, const FChunk& B) { return A.Id < B.Id; });
	bool bMapped = false;
	for (int32 Index = 0; Index < Layout.Chunks.Num(); ++Index)
	{
		FChunk& Chunk = Layout.Chunks[Index];
		if (Chunk.Bytes.IsEmpty() || Chunk.Bytes.Num() > MaxSectionSize ||
		    (Index > 0 && Layout.Chunks[Index - 1].Id == Chunk.Id))
		{
			Error = TEXT("Empty, oversized or duplicate IoStore chunk ") + LexToString(Chunk.Id);
			return false;
		}
		// Each logical stream starts on a fresh block. Physical reads only
		// need 16-byte padding, except for page-aligned memory mappings.
		bMapped = bMapped || Chunk.IsMapped();
		Chunk.VirtualOffset = uint64(Layout.BlockCount) * BlockSize;
		Chunk.DiskOffset = Align(Layout.DataSize, Chunk.IsMapped() ? BlockSize : 16);
		const uint64 Size = static_cast<uint64>(Chunk.Bytes.Num());
		Layout.BlockCount += static_cast<uint32>((Size + BlockSize - 1) / BlockSize);
		Layout.DataSize = Align(Chunk.DiskOffset + Size, 16);
		if (Layout.DataSize > MaxDataSize)
		{
			Error = TEXT("The uncompressed IoStore partition exceeds the Mod size limit.");
			return false;
		}
	}
	if (bMapped)
	{
		Layout.DataSize = Align(Layout.DataSize, BlockSize);
	}
	return true;
}

// TOC block records use little-endian 40- and 24-bit fields. Chunk
// addresses use two big-endian 40-bit fields, even on little-endian hosts.
void AppendLittle(TArray<uint8>& Bytes, uint64 Value, int32 Width)
{
	for (int32 Index = 0; Index < Width; ++Index)
	{
		Bytes.Add(static_cast<uint8>(Value >> (8 * Index)));
	}
}

void AppendAddress(TArray<uint8>& Bytes, uint64 Value)
{
	for (int32 Shift = 32; Shift >= 0; Shift -= 8)
	{
		Bytes.Add(static_cast<uint8>(Value >> Shift));
	}
}

void WriteTocHeader(const FLayout& Layout, TArray<uint8>& Toc)
{
	constexpr ANSICHAR Magic[] = "-==--==--==--==-";
	Toc.Append(reinterpret_cast<const uint8*>(Magic), 16);
	Toc.Add(TocVersion);
	Toc.AddZeroed(3);
	AppendLittle(Toc, TocHeaderSize, 4);
	AppendLittle(Toc, Layout.Chunks.Num(), 4);
	AppendLittle(Toc, Layout.BlockCount, 4);
	AppendLittle(Toc, BlockRecordSize, 4);
	AppendLittle(Toc, 0, 4);  // No compression methods beyond implicit None.
	AppendLittle(Toc, 32, 4); // Reserved bytes per method name.
	AppendLittle(Toc, BlockSize, 4);
	AppendLittle(Toc, Layout.Directory.Num(), 4);
	AppendLittle(Toc, 1, 4); // Single .ucas partition.
	AppendLittle(Toc, Layout.ContainerId.Value(), 8);
	Toc.AddZeroed(16); // Encryption key GUID.
	Toc.Add(static_cast<uint8>(EIoContainerFlags::Indexed));
	Toc.AddZeroed(3);
	AppendLittle(Toc, Layout.Seeds.Num(), 4);
	AppendLittle(Toc, MAX_uint64, 8); // Unlimited partition size.
	AppendLittle(Toc, Layout.Overflow.Num(), 4);
	Toc.AddZeroed(44); // Reserved.
}

bool WriteToc(const FLayout& Layout, FArchive& Output, FString& Error)
{
	TArray<uint8> Toc;
	// One 12-byte ID, 10-byte extent and 24-byte hash/flag record per chunk.
	const int64 Size = TocHeaderSize + 46ll * Layout.Chunks.Num() + int64(BlockRecordSize) * Layout.BlockCount +
	                   4ll * (Layout.Seeds.Num() + Layout.Overflow.Num()) + Layout.Directory.Num();
	if (Size > MaxIndexSize)
	{
		Error = TEXT("The IoStore table of contents exceeds the Mod index limit.");
		return false;
	}
	Toc.Reserve(static_cast<int32>(Size));
	WriteTocHeader(Layout, Toc);
	for (int32 Index : Layout.Rows)
	{
		const FIoChunkId& Id = Layout.Chunks[Index].Id;
		Toc.Append(Id.GetData(), Id.GetSize());
	}
	for (int32 Index : Layout.Rows)
	{
		const FChunk& Chunk = Layout.Chunks[Index];
		AppendAddress(Toc, Chunk.VirtualOffset);
		AppendAddress(Toc, Chunk.Bytes.Num());
	}
	for (int32 Seed : Layout.Seeds)
	{
		AppendLittle(Toc, static_cast<uint32>(Seed), 4);
	}
	for (int32 Row : Layout.Overflow)
	{
		AppendLittle(Toc, Row, 4);
	}
	// The dispatcher indexes blocks by virtual offset, independent of TOC order.
	for (const FChunk& Chunk : Layout.Chunks)
	{
		for (int64 Offset = 0; Offset < Chunk.Bytes.Num(); Offset += BlockSize)
		{
			const int64 Length = FMath::Min<int64>(BlockSize, Chunk.Bytes.Num() - Offset);
			AppendLittle(Toc, Chunk.DiskOffset + Offset, 5);
			AppendLittle(Toc, Length, 3);
			AppendLittle(Toc, Length, 3);
			Toc.Add(0); // Uncompressed.
		}
	}
	Toc.Append(Layout.Directory);
	for (int32 Index : Layout.Rows)
	{
		const FChunk& Chunk = Layout.Chunks[Index];
		const FIoHash Hash = FIoHash::HashBuffer(Chunk.Bytes.GetData(), Chunk.Bytes.Num());
		Toc.Append(Hash.GetBytes(), 20);
		Toc.Add(Chunk.IsMapped() ? 2 : 0);
		Toc.AddZeroed(3);
	}
	if (Toc.Num() != Size)
	{
		Error = TEXT("Inconsistent IoStore TOC record lengths.");
		return false;
	}
	Output.Serialize(Toc.GetData(), Toc.Num());
	if (Output.IsError() || Output.Tell() != Size)
	{
		Error = TEXT("Could not write the IoStore table of contents.");
		return false;
	}
	return true;
}

bool WriteData(const FLayout& Layout, FArchive& Output)
{
	// All writes target a saving archive. The API predates const views.
	static const uint8 Padding[BlockSize] = {};
	uint64 Position = 0;
	for (const FChunk& Chunk : Layout.Chunks)
	{
		if (Chunk.DiskOffset > Position)
		{
			Output.Serialize(const_cast<uint8*>(Padding), Chunk.DiskOffset - Position);
		}
		Output.Serialize(const_cast<uint8*>(Chunk.Bytes.GetData()), Chunk.Bytes.Num());
		if (Output.IsError())
		{
			return false;
		}
		Position = Chunk.DiskOffset + Chunk.Bytes.Num();
	}
	if (Layout.DataSize > Position)
	{
		Output.Serialize(const_cast<uint8*>(Padding), Layout.DataSize - Position);
	}
	return !Output.IsError() && Output.Tell() == static_cast<int64>(Layout.DataSize);
}
} // namespace IoStoreWriter

bool WriteIoStore(const FString& PluginName, TConstArrayView<FZenPackageImage> Packages,
                  TConstArrayView<FIoPayload> Chunks, FArchive& OutToc, FArchive& OutData, FString& Error)
{
	if constexpr (!(ALLOW_NAME_BATCH_SAVING) || sizeof(FFilePackageStoreEntry) != 16 ||
	              sizeof(FFilePackageStoreEntrySoftReferences) != 8 ||
	              EIoContainerHeaderVersion::Latest != EIoContainerHeaderVersion::SoftPackageReferencesOffset)
	{
		Error = TEXT("The host has no compatible IoStore container header encoder.");
		return false;
	}
	if (&OutToc == &OutData || !OutToc.IsSaving() || !OutData.IsSaving() || OutToc.IsError() || OutData.IsError() ||
	    OutToc.Tell() != 0 || OutData.Tell() != 0 || OutToc.TotalSize() > 0 || OutData.TotalSize() > 0)
	{
		Error = TEXT("IoStore requires two distinct empty output streams.");
		return false;
	}
	IoStoreWriter::FLayout Layout;
	if (!IoStoreWriter::CollectChunks(PluginName, Packages, Chunks, Layout, Error) ||
	    !IoStoreWriter::PlanData(Layout, Error) || !IoStoreWriter::BuildDirectory(Layout, Error) ||
	    !IoStoreWriter::WriteToc(Layout, OutToc, Error))
	{
		return false;
	}
	if (!IoStoreWriter::WriteData(Layout, OutData))
	{
		Error = TEXT("Could not write the IoStore data partition.");
		return false;
	}
	return true;
}
} // namespace ModContent
