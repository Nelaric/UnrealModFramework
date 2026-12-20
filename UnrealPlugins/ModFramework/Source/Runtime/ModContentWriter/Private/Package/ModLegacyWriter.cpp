// Copyright (c) 2026 Nelaric Contributors
/** @file ModLegacyWriter.cpp
 * @brief Writes a split cooked package using the installed runtime's public
 * table serializers.
 */
#include "Package/ModLegacyWriter.h"

#include "Package/ModPackageLinker.h"
#include "IO/IoHash.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"
#include "UObject/PackageFileSummary.h"

namespace ModContent
{
namespace
{
/** @brief Maps UE's process-local names to deterministic package indices
 * while writing the file tables.
 */
class FLegacyHeaderArchive final : public FMemoryWriter
{
public:
	explicit FLegacyHeaderArchive(TArray<uint8>& Buffer, const FLinkedPackage& Package) : FMemoryWriter(Buffer, true)
	{
		SetFilterEditorOnly(true);
		SetUEVer(GPackageFileUEVersion);
		SetLicenseeUEVer(GPackageFileLicenseeUEVersion);
		SetUseUnversionedPropertySerialization((Package.PackageFlags & PKG_UnversionedProperties) != 0);
		SetCustomVersions(Package.CustomVersions);
		NameIndices.Reserve(Package.Names.Num());
		for (int32 Index = 0; Index < Package.Names.Num(); ++Index)
		{
			NameIndices.Add(Package.Names[Index].GetDisplayIndex(), Index);
		}
	}

	using FMemoryWriter::operator<<;

	FArchive& operator<<(FName& Value) override
	{
		const int32* Index = NameIndices.Find(Value.GetDisplayIndex());
		if (!Index)
		{
			SetError();
			return *this;
		}
		int32 Number = Value.GetNumber();
		int32 LocalIndex = *Index;
		return *this << LocalIndex << Number;
	}

	void Serialize(void* Data, int64 Num) override
	{
		// TMemoryWriter<32> treats an overflowing allocation as fatal, so never delegate one.
		constexpr int64 MaxHeaderBytes = 256ll * 1024 * 1024;
		if (IsError() || Num < 0 || Num > MaxHeaderBytes - Tell())
		{
			SetError();
			return;
		}
		FMemoryWriter::Serialize(Data, Num);
	}

private:
	TMap<FNameEntryId, int32> NameIndices;
};

FPackageFileSummary CreateSummary(const FLinkedPackage& Package)
{
	FPackageFileSummary Summary;
	Summary.Tag = static_cast<int32>(PACKAGE_FILE_TAG);
	Summary.SetToLatestFileVersions(false);
	Summary.PackageName = Package.PackageName;
	Summary.NameCount = Package.Names.Num();
	Summary.NamesReferencedFromExportDataCount = Summary.NameCount;
	Summary.ImportCount = Package.Imports.Num();
	Summary.ExportCount = Package.Exports.Num();
	Summary.PreloadDependencyCount = Package.Dependencies.Num();
	Summary.PayloadTocOffset = INDEX_NONE;
	Summary.DataResourceOffset = INDEX_NONE;
	Summary.Generations.AddZeroed();
	Summary.Generations[0].ExportCount = Summary.ExportCount;
	Summary.Generations[0].NameCount = Summary.NameCount;
	Summary.SavedByEngineVersion = FEngineVersion::Current();
	Summary.CompatibleWithEngineVersion = FEngineVersion::CompatibleWith();
	return Summary;
}

// The installed DLL exports the summary serializer but not its flag and custom-version setters.
// Re-encode these two wire fields at the documented version boundary. Keep the rest of the summary
// in the native format, including any platform-specific fields. Never patch an engine object.
bool WriteSummary(FArchive& Header, FPackageFileSummary& Summary, const FLinkedPackage& Package, int64& HashOffset)
{
	TArray<uint8> Native;
	FMemoryWriter Writer(Native, true);
	Writer.SetFilterEditorOnly(true);
	Writer << Summary;

	FMemoryReader Reader(Native, true);
	uint32 Tag = 0;
	int32 Format = 0;
	int32 LegacyVersion = 0;
	FPackageFileVersion Version;
	int32 Licensee = 0;
	Reader << Tag << Format << LegacyVersion << Version << Licensee;
	if (Writer.IsError() || Reader.IsError() || Tag != PACKAGE_FILE_TAG || Format != -9 ||
	    Version != GPackageFileUEVersion || Version < EUnrealEngineObjectUE5Version::PACKAGE_SAVED_HASH ||
	    Licensee != GPackageFileLicenseeUEVersion)
	{
		return false;
	}

	HashOffset = Reader.Tell();
	FIoHash SavedHash;
	int32 HeaderSize = 0;
	Reader << SavedHash << HeaderSize;
	const int64 VersionsOffset = Reader.Tell();
	int32 VersionCount = 0;
	FString PackageName;
	uint32 Flags = 0;
	Reader << VersionCount;
	if (Reader.IsError() || !SavedHash.IsZero() || HeaderSize != Summary.TotalHeaderSize || VersionCount != 0)
	{
		return false;
	}
	Reader << PackageName << Flags;
	if (Reader.IsError() || PackageName != Package.PackageName || Flags != 0)
	{
		return false;
	}

	Header.Serialize(Native.GetData(), VersionsOffset);
	FCustomVersionContainer Versions = Package.CustomVersions;
	Versions.Serialize(Header, ECustomVersionSerializationFormat::Optimized);
	Flags = Package.PackageFlags;
	Header << PackageName << Flags;
	Header.Serialize(Native.GetData() + Reader.Tell(), Native.Num() - Reader.Tell());
	return !Header.IsError();
}

void WriteExports(FArchive& Header, const FLinkedPackage& Package, int32 HeaderSize)
{
	for (const FObjectExport& Source : Package.Exports)
	{
		// Split package offsets use the virtual concatenation of .uasset and .uexp.
		FObjectExport Export = Source;
		Export.SerialOffset += HeaderSize;
		Header << Export;
	}
}

void WriteTables(FArchive& Header, const FLinkedPackage& Package, FPackageFileSummary& Summary)
{
	Summary.NameOffset = static_cast<int32>(Header.Tell());
	for (FName Name : Package.Names)
	{
		Name.GetDisplayNameEntry()->Write(Header);
	}

	// Paths in the cooked stream are inline, so no soft-object lookup table is needed.
	Summary.ImportOffset = static_cast<int32>(Header.Tell());
	for (const FObjectImport& Source : Package.Imports)
	{
		FObjectImport Import = Source;
		Header << Import;
	}
	Summary.ExportOffset = static_cast<int32>(Header.Tell());
	WriteExports(Header, Package, 0);

	Summary.DependsOffset = static_cast<int32>(Header.Tell());
	// Cooked dependency edges live in the EDL table. The older per-export lists are empty.
	int32 Empty = 0;
	for (int32 Index = 0; Index < Summary.ExportCount; ++Index)
	{
		Header << Empty;
	}
	Summary.PreloadDependencyOffset = static_cast<int32>(Header.Tell());
	for (FPackageIndex Dependency : Package.Dependencies)
	{
		Header << Dependency;
	}
	if (!Package.Resources.IsEmpty())
	{
		Summary.DataResourceOffset = static_cast<int32>(Header.Tell());
		TArray<FObjectDataResource> Resources = Package.Resources;
		FObjectDataResource::Serialize(Header, Resources);
	}
	Summary.TotalHeaderSize = static_cast<int32>(Header.Tell());
	Summary.BulkDataStartOffset = Header.Tell() + Package.Payload.Num();
}

/** @brief Reads newly emitted package names exactly as FLinkerLoad will do on
 * the target.
 */
class FLegacyHeaderReader final : public FMemoryReader
{
public:
	FLegacyHeaderReader(const TArray<uint8>& Buffer, TConstArrayView<FName> InNames)
	    : FMemoryReader(Buffer, true), Names(InNames)
	{
	}

	using FMemoryReader::operator<<;

	FArchive& operator<<(FName& Value) override
	{
		int32 Index = INDEX_NONE;
		int32 Number = 0;
		*this << Index << Number;
		if (IsError() || !Names.IsValidIndex(Index) || Number < 0)
		{
			SetError();
			return *this;
		}
		Value = FName(Names[Index], Number);
		return *this;
	}

private:
	TConstArrayView<FName> Names;
};

bool ReadSymbols(FArchive& Reader, const FPackageFileSummary& Summary, const FLinkedPackage& Package)
{
	if (Reader.Tell() != Summary.NameOffset || Summary.NameCount != Package.Names.Num() ||
	    Summary.ImportCount != Package.Imports.Num() || Summary.ExportCount != Package.Exports.Num())
	{
		return false;
	}
	for (FName Expected : Package.Names)
	{
		FNameEntrySerialized Entry(ENAME_LinkerConstructor);
		Reader << Entry;
		if (Reader.IsError() || FName(Entry).GetDisplayIndex() != Expected.GetDisplayIndex())
		{
			return false;
		}
	}
	if (Reader.Tell() != Summary.ImportOffset)
	{
		return false;
	}
	for (const FObjectImport& Expected : Package.Imports)
	{
		FObjectImport Import;
		Reader << Import;
		if (Reader.IsError() || Import.ObjectName != Expected.ObjectName || Import.OuterIndex != Expected.OuterIndex ||
		    Import.ClassPackage != Expected.ClassPackage || Import.ClassName != Expected.ClassName)
		{
			return false;
		}
	}
	return Reader.Tell() == Summary.ExportOffset;
}

bool ReadOffsets(FArchive& Reader, const FPackageFileSummary& Summary, const FLinkedPackage& Package)
{
	for (const FObjectExport& Expected : Package.Exports)
	{
		FObjectExport Export;
		Reader << Export;
		if (Reader.IsError() || Export.SerialOffset != Summary.TotalHeaderSize + Expected.SerialOffset ||
		    Export.SerialSize != Expected.SerialSize || Export.ObjectName != Expected.ObjectName ||
		    Export.ScriptSerializationStartOffset != Expected.ScriptSerializationStartOffset ||
		    Export.ScriptSerializationEndOffset != Expected.ScriptSerializationEndOffset ||
		    Export.TemplateIndex != Expected.TemplateIndex || Export.ClassIndex != Expected.ClassIndex ||
		    Export.OuterIndex != Expected.OuterIndex || Export.SuperIndex != Expected.SuperIndex ||
		    Export.ObjectFlags != Expected.ObjectFlags ||
		    Export.FirstExportDependency != Expected.FirstExportDependency)
		{
			return false;
		}
	}
	if (Reader.Tell() != Summary.DependsOffset || Summary.PreloadDependencyCount != Package.Dependencies.Num() ||
	    Summary.PreloadDependencyOffset != Reader.Tell() + int64(sizeof(int32)) * Summary.ExportCount)
	{
		return false;
	}
	Reader.Seek(Summary.PreloadDependencyOffset);
	for (FPackageIndex Expected : Package.Dependencies)
	{
		FPackageIndex Reference;
		Reader << Reference;
		if (Reader.IsError() || Reference != Expected)
		{
			return false;
		}
	}
	if (!Package.Resources.IsEmpty())
	{
		if (Reader.Tell() != Summary.DataResourceOffset)
		{
			return false;
		}
		TArray<FObjectDataResource> Resources;
		FObjectDataResource::Serialize(Reader, Resources);
		if (Resources.Num() != Package.Resources.Num())
		{
			return false;
		}
	}
	return !Reader.IsError() && Reader.Tell() == Summary.TotalHeaderSize;
}

// The native reader applies header flags while decoding the remainder. Verify
// that the selected protocol reconstructs the actual package tables and offsets.
bool ValidateHeader(const TArray<uint8>& Buffer, const FLinkedPackage& Package)
{
	FLegacyHeaderReader Reader(Buffer, Package.Names);
	FPackageFileSummary Summary;
	Reader << Summary;
	if (Reader.IsError() || Summary.TotalHeaderSize != Buffer.Num() ||
	    Summary.GetPackageFlags() != Package.PackageFlags || Summary.PackageName != Package.PackageName ||
	    Summary.GetFileVersionUE() != GPackageFileUEVersion ||
	    Summary.BulkDataStartOffset != int64(Buffer.Num()) + Package.Payload.Num() ||
	    Summary.GetCustomVersionContainer().GetAllVersions().Num() != Package.CustomVersions.GetAllVersions().Num())
	{
		return false;
	}
	Reader.SetUEVer(Summary.GetFileVersionUE());
	Reader.SetLicenseeUEVer(Summary.GetFileVersionLicenseeUE());
	Reader.SetCustomVersions(Summary.GetCustomVersionContainer());
	Reader.SetUseUnversionedPropertySerialization((Summary.GetPackageFlags() & PKG_UnversionedProperties) != 0);
	return ReadSymbols(Reader, Summary, Package) && ReadOffsets(Reader, Summary, Package);
}

bool BuildHeader(const FLinkedPackage& Package, TArray<uint8>& Buffer)
{
	FPackageFileSummary Summary = CreateSummary(Package);
	FLegacyHeaderArchive Header(Buffer, Package);
	int64 HashOffset = 0;
	if (!WriteSummary(Header, Summary, Package, HashOffset))
	{
		return false;
	}
	WriteTables(Header, Package, Summary);
	if (Header.IsError())
	{
		return false;
	}
	Header.Seek(Summary.ExportOffset);
	WriteExports(Header, Package, Summary.TotalHeaderSize);
	if (Header.Tell() != Summary.DependsOffset)
	{
		return false;
	}
	Header.Seek(0);
	if (!WriteSummary(Header, Summary, Package, HashOffset) || Header.Tell() != Summary.NameOffset)
	{
		return false;
	}

	// Hash the file with its digest slot zeroed, excluding the external bulk file and end marker.
	FIoHashBuilder Hasher;
	Hasher.Update(Buffer.GetData(), Buffer.Num());
	Hasher.Update(Package.Payload.GetData(), Package.Payload.Num());
	FIoHash Hash = Hasher.Finalize();
	Header.Seek(HashOffset);
	Header << Hash;

	return !Header.IsError() && ValidateHeader(Buffer, Package);
}
} // namespace

bool WriteLegacyPackage(const FLinkedPackage& Package, TArray<uint8>& Header, TArray<uint8>& Exports, FString& Error)
{
	TArray<uint8> Buffer;
	if (Package.Payload.Num() > MAX_int32 - static_cast<int32>(sizeof(uint32)) || !BuildHeader(Package, Buffer))
	{
		Error = FString::Printf(TEXT("The installed legacy package layout cannot encode '%s'."), *Package.PackageName);
		return false;
	}

	Header = MoveTemp(Buffer);
	Exports = Package.Payload;
	const uint32 Tag = PACKAGE_FILE_TAG;
	Exports.Append(reinterpret_cast<const uint8*>(&Tag), sizeof(Tag));
	return true;
}
} // namespace ModContent
