// Copyright (c) 2026 Nelaric Contributors
/** @file ModPackageCache.cpp
 * @brief Stores the native payload first so a cache hit can transfer its
 * allocation directly to the container planner in ModContentWriter.
 */
#include "Package/ModPackageCache.h"

#include "ModDerivedData.h"
#include "ModPortableContent.h"
#include "Serialization/AsyncLoading2.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"
#include "UObject/PackageFileSummary.h"

namespace ModContent
{
namespace PackageCache
{
constexpr uint32 LegacyVersion = 0x31474c4d; // MLG1
constexpr uint32 ZenVersion = 0x314e5a4d;    // MZN1

// Only the virtual package identity belongs here. The archive's display
// name and its staged filename can differ between two uses of this entry.
struct FFooter
{
	static constexpr int32 Size = 7 * sizeof(uint32) + sizeof(uint64);
	uint32 Format = 0;
	uint64 PackageId = 0;
	int32 PayloadBytes = 0;
	int32 HeaderBytes = 0;
	int32 BulkBytes = 0;
	int32 Imports = 0;
	int32 Shaders = 0;
	int32 SoftReferences = 0;

	void Serialize(FArchive& Ar)
	{
		Ar << Format << PackageId << PayloadBytes << HeaderBytes << BulkBytes << Imports << Shaders << SoftReferences;
	}

	int64 RecordSize() const
	{
		return int64(Size) + PayloadBytes + HeaderBytes + BulkBytes + 8ll * (int64(Imports) + SoftReferences) +
		       20ll * Shaders;
	}

	bool Matches(const FPortablePackage& Source, bool bIoStore, int32 Bytes) const
	{
		if (Format != (bIoStore ? ZenVersion : LegacyVersion) ||
		    PackageId != FPackageId::FromName(FName(*Source.PackageName)).Value() || PayloadBytes <= 0 ||
		    HeaderBytes < 0 || BulkBytes < 0 || RecordSize() != Bytes)
		{
			return false;
		}
		if (!bIoStore)
		{
			return HeaderBytes > 0 && Imports == 0 && Shaders == 0 && SoftReferences == 0;
		}
		// A single package cannot have more shader hashes than would fit
		// in the entire 32 MiB package store.
		return HeaderBytes == 0 && Imports >= 0 && Imports <= Source.Imports.Num() && Shaders >= 0 &&
		       Shaders <= (32 * 1024 * 1024) / 20 && SoftReferences >= 0 &&
		       SoftReferences <= Source.SoftReferences.Num();
	}
};

void SerializeSideData(FArchive& Ar, FNativePackage& Package)
{
	Ar.Serialize(Package.LegacyHeader.GetData(), Package.LegacyHeader.Num());
	Ar.Serialize(Package.Bulk.GetData(), Package.Bulk.Num());
	for (FPackageId& Id : Package.Zen.ImportedPackages)
	{
		Ar << Id;
	}
	for (FSHAHash& Hash : Package.Zen.ShaderMapHashes)
	{
		Ar << Hash;
	}
	for (FPackageId& Id : Package.Zen.SoftReferences)
	{
		Ar << Id;
	}
}

// The cache authenticates bytes produced by a trusted writer. Check their
// current protocol and graph before passing them to a different consumer.
bool MatchesZen(const FPortablePackage& Source, TConstArrayView<uint8> Payload)
{
	FZenPackageSummary Summary;
	if (Payload.Num() < int32(sizeof(Summary)))
	{
		return false;
	}
	FMemory::Memcpy(&Summary, Payload.GetData(), sizeof(Summary));
	return Summary.bHasVersioningInfo == 1 && Summary.Name.GetType() == FMappedName::EType::Package &&
	       Summary.HeaderSize <= uint32(Payload.Num()) &&
	       Summary.ImportedPublicExportHashesOffset >= int32(sizeof(Summary)) &&
	       Summary.ImportMapOffset >= Summary.ImportedPublicExportHashesOffset &&
	       int64(Summary.ExportMapOffset) - Summary.ImportMapOffset ==
	           int64(Source.Imports.Num()) * int64(sizeof(FPackageObjectIndex)) &&
	       int64(Summary.ExportBundleEntriesOffset) - Summary.ExportMapOffset ==
	           int64(Source.Exports.Num()) * int64(sizeof(FExportMapEntry)) &&
	       int64(Summary.DependencyBundleHeadersOffset) - Summary.ExportBundleEntriesOffset ==
	           2ll * Source.Exports.Num() * int64(sizeof(FExportBundleEntry)) &&
	       int64(Summary.DependencyBundleEntriesOffset) - Summary.DependencyBundleHeadersOffset ==
	           int64(Source.Exports.Num()) * int64(sizeof(FDependencyBundleHeader)) &&
	       Summary.ImportedPackageNamesOffset >= Summary.DependencyBundleEntriesOffset &&
	       int64(Summary.ImportedPackageNamesOffset) + sizeof(uint32) <= Summary.HeaderSize;
}

bool MatchesLegacy(const FPortablePackage& Source, const TArray<uint8>& Header, TConstArrayView<uint8> Exports)
{
	if (Exports.Num() < int32(sizeof(uint32)))
	{
		return false;
	}
	uint32 Tag;
	FMemory::Memcpy(&Tag, Exports.GetData() + Exports.Num() - sizeof(Tag), sizeof(Tag));
	FMemoryReader Reader(Header, true);
	FPackageFileSummary Summary;
	Reader << Summary;
	return Tag == PACKAGE_FILE_TAG && !Reader.IsError() && Summary.Tag == PACKAGE_FILE_TAG &&
	       Summary.PackageName.Equals(Source.PackageName, ESearchCase::CaseSensitive) &&
	       Summary.TotalHeaderSize == Header.Num() && Summary.GetFileVersionUE() == GPackageFileUEVersion &&
	       Summary.ImportCount == Source.Imports.Num() && Summary.ExportCount == Source.Exports.Num() &&
	       Summary.BulkDataStartOffset == int64(Header.Num()) + Exports.Num() - int32(sizeof(Tag));
}
} // namespace PackageCache

bool ReadCachedPackage(const FPortablePackage& Source, const FString& Key, bool bIoStore, FNativePackage& Out)
{
	TArray<uint8> Record;
	if (!ReadDerivedData(ECacheLayer::Package, Key, Record) || Record.Num() < PackageCache::FFooter::Size)
	{
		return false;
	}

	// Read only fixed-size fields until every variable-sized allocation is
	// accounted for. Old formats and malformed entries are cache misses.
	FMemoryReader Reader(Record, true);
	PackageCache::FFooter Footer;
	const int32 End = Record.Num() - Footer.Size;
	Reader.Seek(End);
	Footer.Serialize(Reader);
	if (Reader.IsError() || Reader.Tell() != Record.Num() || !Footer.Matches(Source, bIoStore, Record.Num()))
	{
		return false;
	}

	FNativePackage Package;
	Package.LegacyHeader.SetNumUninitialized(Footer.HeaderBytes);
	Package.Bulk.SetNumUninitialized(Footer.BulkBytes);
	Package.Zen.ImportedPackages.SetNum(Footer.Imports);
	Package.Zen.ShaderMapHashes.SetNum(Footer.Shaders);
	Package.Zen.SoftReferences.SetNum(Footer.SoftReferences);
	Reader.Seek(Footer.PayloadBytes);
	PackageCache::SerializeSideData(Reader, Package);
	if (Reader.IsError() || Reader.Tell() != End)
	{
		return false;
	}

	Record.SetNum(Footer.PayloadBytes);
	if (bIoStore)
	{
		if (!PackageCache::MatchesZen(Source, Record))
		{
			return false;
		}
		Package.Zen.PackageName = Source.PackageName;
		Package.Zen.Bytes = MoveTemp(Record);
	}
	else
	{
		if (!PackageCache::MatchesLegacy(Source, Package.LegacyHeader, Record))
		{
			return false;
		}
		Package.LegacyExports = MoveTemp(Record);
	}
	Out = MoveTemp(Package);
	return true;
}

void CacheNativePackage(const FString& PackageName, const FString& Key, FNativePackage& Package)
{
	const bool bIoStore = !Package.Zen.Bytes.IsEmpty();
	TArray<uint8>& Record = bIoStore ? Package.Zen.Bytes : Package.LegacyExports;
	PackageCache::FFooter Footer;
	Footer.Format = bIoStore ? PackageCache::ZenVersion : PackageCache::LegacyVersion;
	Footer.PackageId = FPackageId::FromName(FName(*PackageName)).Value();
	Footer.PayloadBytes = Record.Num();
	Footer.HeaderBytes = Package.LegacyHeader.Num();
	Footer.BulkBytes = Package.Bulk.Num();
	Footer.Imports = Package.Zen.ImportedPackages.Num();
	Footer.Shaders = Package.Zen.ShaderMapHashes.Num();
	Footer.SoftReferences = Package.Zen.SoftReferences.Num();
	const int64 Size = Footer.RecordSize();
	if (Size > MaxSectionSize)
	{
		return;
	}

	// No payload alias is exposed until this call returns. Temporarily
	// append the side data to avoid copying a second full export bundle.
	Record.Reserve(int32(Size));
	FMemoryWriter Writer(Record, true, true);
	PackageCache::SerializeSideData(Writer, Package);
	Footer.Serialize(Writer);
	if (!Writer.IsError() && Writer.Tell() == Size)
	{
		WriteDerivedData(ECacheLayer::Package, Key, Record);
	}
	Record.SetNum(Footer.PayloadBytes);
}
} // namespace ModContent
