// Copyright (c) 2026 Nelaric Contributors
/** @file ModMaterialExport.cpp
 * @brief Resolves cooked material exports in Pak and IoStore games.
 */
#include "ModMaterialExport.h"

#include "ModMaterialShaderMap.h"

#include "HAL/Event.h"
#include "HAL/PlatformFile.h"
#include "HAL/PlatformFileManager.h"
#include "Hash/CityHash.h"
#include "IO/IoDispatcher.h"
#include "IO/PackageStore.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Serialization/AsyncLoading2.h"
#include "Serialization/MemoryReader.h"
#include "UObject/ObjectResource.h"
#include "UObject/PackageFileSummary.h"

namespace ModContent::MaterialMaps
{
namespace
{
constexpr int32 MaxHeaderBytes = 16 * 1024 * 1024;
constexpr int32 MaxTableEntries = 65536;

/// A package-relative range, measured from the end of its header.
struct FExportRange
{
	uint64 Offset = 0;
	uint64 Size = 0;

	bool Select(uint64 Start, uint64 Length, uint64 Available)
	{
		if (Size || !Length || Length > MaxMaterialExportBytes || Start > Available || Length > Available - Start)
		{
			return false;
		}
		Offset = Start;
		Size = Length;
		return true;
	}
};

// The dispatcher owns its read buffer. Drain cancellation before the
// event returns to its pool, so no callback can outlive the worker.
bool ReadRange(const FIoChunkId& Chunk, uint64 Offset, uint64 Size, TFunctionRef<bool()> IsCancelled,
               TArray<uint8>& Out)
{
	if (IsCancelled() || !Size || Size > MaxMaterialExportBytes)
	{
		return false;
	}
	FEventRef Done;
	FIoBatch Batch = FIoDispatcher::Get().NewBatch();
	FIoRequest Request = Batch.Read(Chunk, FIoReadOptions(Offset, Size), IoDispatcherPriority_Medium);
	Batch.IssueAndTriggerEvent(Done.Get());
	while (!Done->Wait(20))
	{
		if (IsCancelled())
		{
			Request.Cancel();
			Done->Wait();
			return false;
		}
	}
	const FIoBuffer* Buffer = Request.GetResult();
	if (!Buffer || Buffer->DataSize() != Size || IsCancelled())
	{
		return false;
	}
	Out.Reset();
	Out.Append(Buffer->Data(), int32(Size));
	return true;
}

bool FindZenExport(const FProgram& Program, const FZenPackageSummary& Summary, const TArray<uint8>& Header,
                   uint64 Available, FExportRange& Range)
{
	FMemoryReader Reader(Header, true);
	Reader.ArMaxSerializeSize = MaxHeaderBytes;
	Reader.Seek(sizeof(FZenPackageSummary));
	if (Summary.bHasVersioningInfo)
	{
		FZenPackageVersioningInfo ZenVersions;
		Reader << ZenVersions;
		if (Reader.IsError() || ZenVersions.PackageVersion != GPackageFileUEVersion ||
		    ZenVersions.LicenseeVersion != GPackageFileLicenseeUEVersion)
		{
			return false;
		}
	}
	// UE 5.6 places the cell offsets before the name batch. Cell imports
	// terminate the object export map, even if the cell map is empty.
	FZenPackageCellOffsets Cells{};
	Reader << Cells.CellImportMapOffset << Cells.CellExportMapOffset;
	if (Reader.IsError() || Summary.ExportMapOffset < Reader.Tell() ||
	    Summary.ExportMapOffset >= Cells.CellImportMapOffset || Cells.CellImportMapOffset > Cells.CellExportMapOffset ||
	    Cells.CellExportMapOffset > Summary.ExportBundleEntriesOffset ||
	    Summary.ExportBundleEntriesOffset > Header.Num())
	{
		return false;
	}
	const int32 TableSize = Cells.CellImportMapOffset - Summary.ExportMapOffset;
	constexpr int32 Stride = sizeof(FExportMapEntry);
	if (TableSize % Stride || TableSize / Stride > MaxTableEntries)
	{
		return false;
	}

	// The hash is scoped to the package and uses the lower-case relative
	// export path. A top-level asset has exactly one path component.
	const FString Asset = Program.AssetName.ToString().ToLower();
	const uint64 Hash = CityHash64(reinterpret_cast<const char*>(*Asset), uint32(Asset.Len() * sizeof(TCHAR)));
	const FString ClassPath =
	    Program.bBaseMaterial ? TEXT("/Script/Engine.Material") : TEXT("/Script/Engine.MaterialInstanceConstant");
	const auto Class = FPackageObjectIndex::FromScriptPath(ClassPath);
	for (int32 Offset = Summary.ExportMapOffset; Offset < Cells.CellImportMapOffset; Offset += Stride)
	{
		FExportMapEntry Entry;
		FMemory::Memcpy(&Entry, Header.GetData() + Offset, sizeof(Entry));
		if (Entry.PublicExportHash != Hash)
		{
			continue;
		}
		if (!Entry.OuterIndex.IsNull() || Entry.ClassIndex != Class || !(Entry.ObjectFlags & RF_Public) ||
		    !Range.Select(Entry.CookedSerialOffset, Entry.CookedSerialSize, Available))
		{
			return false;
		}
	}
	return Range.Size != 0;
}

bool ReadZen(const FProgram& Program, const FIoChunkId& Chunk, TFunctionRef<bool()> IsCancelled, TArray<uint8>& Out)
{
	auto Total = FIoDispatcher::Get().GetSizeForChunk(Chunk);
	if (!Total.IsOk() || Total.ValueOrDie() < sizeof(FZenPackageSummary))
	{
		return false;
	}
	TArray<uint8> Header;
	if (!ReadRange(Chunk, 0, sizeof(FZenPackageSummary), IsCancelled, Header))
	{
		return false;
	}
	FZenPackageSummary Summary;
	FMemory::Memcpy(&Summary, Header.GetData(), sizeof(Summary));
	if (Summary.bHasVersioningInfo > 1 || !(Summary.PackageFlags & PKG_Cooked) ||
	    Summary.HeaderSize < sizeof(Summary) || Summary.HeaderSize > MaxHeaderBytes ||
	    Summary.HeaderSize >= Total.ValueOrDie() || Summary.Name.GetType() != FMappedName::EType::Package ||
	    !ReadRange(Chunk, 0, Summary.HeaderSize, IsCancelled, Header) ||
	    FMemory::Memcmp(&Summary, Header.GetData(), sizeof(Summary)) != 0)
	{
		return false;
	}
	FExportRange Range;
	return FindZenExport(Program, Summary, Header, Total.ValueOrDie() - Summary.HeaderSize, Range) &&
	       ReadRange(Chunk, Summary.HeaderSize + Range.Offset, Range.Size, IsCancelled, Out);
}

/// Legacy object headers use package-local indices instead of text names.
class FPackageReader final : public FMemoryReader
{
public:
	explicit FPackageReader(const TArray<uint8>& Header) : FMemoryReader(Header, true)
	{
		SetFilterEditorOnly(true);
		ArMaxSerializeSize = MaxHeaderBytes;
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

	bool ReadNames(const FPackageFileSummary& Summary)
	{
		SetUEVer(Summary.GetFileVersionUE());
		SetLicenseeUEVer(Summary.GetFileVersionLicenseeUE());
		SetCustomVersions(Summary.GetCustomVersionContainer());
		SetUseUnversionedPropertySerialization((Summary.GetPackageFlags() & PKG_UnversionedProperties) != 0);
		Seek(Summary.NameOffset);
		Names.Reserve(Summary.NameCount);
		for (int32 Index = 0; Index < Summary.NameCount; ++Index)
		{
			FNameEntrySerialized Name(ENAME_LinkerConstructor);
			*this << Name;
			if (IsError())
			{
				return false;
			}
			Names.Add(FName(Name));
		}
		return true;
	}

private:
	TArray<FName> Names;
};

bool FindPakExport(const FProgram& Program, const TArray<uint8>& Header, int64 Available, FExportRange& Range)
{
	FPackageReader Reader(Header);
	FPackageFileSummary Summary;
	Reader << Summary;
	if (Reader.IsError() || Summary.Tag != PACKAGE_FILE_TAG || !(Summary.GetPackageFlags() & PKG_Cooked) ||
	    Summary.TotalHeaderSize != Header.Num() || Summary.GetFileVersionUE() != GPackageFileUEVersion ||
	    FName(*Summary.PackageName) != Program.PackageName || Summary.NameOffset < Reader.Tell() ||
	    Summary.NameOffset >= Header.Num() || Summary.ExportOffset < Reader.Tell() ||
	    Summary.ExportOffset >= Header.Num() || Summary.ImportOffset < Reader.Tell() ||
	    Summary.ImportOffset >= Header.Num() || Summary.NameCount <= 0 || Summary.NameCount > MaxTableEntries ||
	    Summary.ImportCount <= 0 || Summary.ImportCount > MaxTableEntries || Summary.ExportCount <= 0 ||
	    Summary.ExportCount > MaxTableEntries || !Reader.ReadNames(Summary))
	{
		return false;
	}

	Reader.Seek(Summary.ImportOffset);
	TArray<FObjectImport> Imports;
	Imports.SetNum(Summary.ImportCount);
	for (FObjectImport& Import : Imports)
	{
		Reader << Import;
		if (Reader.IsError())
		{
			return false;
		}
	}
	const FName ClassName(Program.bBaseMaterial ? TEXT("Material") : TEXT("MaterialInstanceConstant"));
	Reader.Seek(Summary.ExportOffset);
	for (int32 Index = 0; Index < Summary.ExportCount; ++Index)
	{
		FObjectExport Export;
		Reader << Export;
		if (Reader.IsError())
		{
			return false;
		}
		if (Export.ObjectName != Program.AssetName || !Export.OuterIndex.IsNull())
		{
			continue;
		}
		if (!Export.ClassIndex.IsImport() || !Imports.IsValidIndex(Export.ClassIndex.ToImport()) ||
		    !(Export.ObjectFlags & RF_Public) || Export.SerialOffset < Summary.TotalHeaderSize ||
		    Export.SerialSize <= 0 ||
		    !Range.Select(Export.SerialOffset - Summary.TotalHeaderSize, Export.SerialSize, Available))
		{
			return false;
		}
		const FObjectImport& Class = Imports[Export.ClassIndex.ToImport()];
		if (Class.ObjectName != ClassName || !Class.OuterIndex.IsImport() ||
		    !Imports.IsValidIndex(Class.OuterIndex.ToImport()) ||
		    Imports[Class.OuterIndex.ToImport()].ObjectName != TEXT("/Script/Engine"))
		{
			return false;
		}
	}
	return Range.Size != 0;
}

// Never reopen an arbitrary loose path. Resolve the names supplied by the
// host registry through the mounted platform file and require Pak storage.
bool ReadPak(const FProgram& Program, TFunctionRef<bool()> IsCancelled, TArray<uint8>& Out)
{
	IPlatformFile* Pak = FPlatformFileManager::Get().FindPlatformFile(TEXT("PakFile"));
	FString AssetPath;
	if (!Pak || IsCancelled() ||
	    !FPackageName::TryConvertLongPackageNameToFilename(Program.PackageName.ToString(), AssetPath, TEXT(".uasset")))
	{
		return false;
	}
	const FString PayloadPath = FPaths::ChangeExtension(AssetPath, TEXT("uexp"));
	for (const FString& File : {AssetPath, PayloadPath})
	{
		const FString Location = Pak->ConvertToAbsolutePathForExternalAppForRead(*File);
		if (!Location.StartsWith(TEXT("Pak: ")) || Location.Contains(TEXT("/Mods/")))
		{
			return false;
		}
	}
	TUniquePtr<IFileHandle> HeaderFile(Pak->OpenRead(*AssetPath));
	TUniquePtr<IFileHandle> PayloadFile(Pak->OpenRead(*PayloadPath));
	const int64 HeaderSize = HeaderFile ? HeaderFile->Size() : 0;
	const int64 PayloadSize = PayloadFile ? PayloadFile->Size() : 0;
	if (HeaderSize <= 0 || HeaderSize > MaxHeaderBytes || PayloadSize <= 0)
	{
		return false;
	}
	TArray<uint8> Header;
	Header.SetNumUninitialized(int32(HeaderSize));
	FExportRange Range;
	if (!HeaderFile->Read(Header.GetData(), Header.Num()) || !FindPakExport(Program, Header, PayloadSize, Range) ||
	    IsCancelled() || !PayloadFile->Seek(Range.Offset))
	{
		return false;
	}
	Out.SetNumUninitialized(int32(Range.Size));
	return PayloadFile->Read(Out.GetData(), Out.Num()) && !IsCancelled();
}
} // namespace

bool ReadCookedExport(const FProgram& Program, TFunctionRef<bool()> IsCancelled, TArray<uint8>& Out, FString& Error)
{
	const FString Name = Program.PackageName.ToString();
	if (IsInGameThread() || Program.AssetName.IsNone() || !FPackageName::IsValidLongPackageName(Name) ||
	    Name.StartsWith(TEXT("/Mod_")) || Name.StartsWith(TEXT("/Game/")) || IsCancelled())
	{
		Error = TEXT("Invalid or cancelled host material request.");
		return false;
	}
	if (FIoDispatcher::IsInitialized())
	{
		bool bZen = false;
		const FPackageId Id = FPackageId::FromName(Program.PackageName);
		const auto Chunk = CreateIoChunkId(Id.Value(), 0, EIoChunkType::ExportBundleData);
		FPackageStore& Store = FPackageStore::Get();
		{
			FPackageStoreReadScope Scope(Store);
			FPackageStoreEntry Entry;
			FName Source;
			FPackageId Destination;
			const auto Status = Store.GetPackageStoreEntry(Id, Program.PackageName, Entry);
			if (Store.GetPackageRedirectInfo(Id, Source, Destination) ||
			    (Status != EPackageStoreEntryStatus::Missing && Status != EPackageStoreEntryStatus::Ok))
			{
				Error = TEXT("Unavailable or redirected material package: ") + Name;
				return false;
			}
			bZen = Status == EPackageStoreEntryStatus::Ok;
		}
		if (bZen)
		{
			if (ReadZen(Program, Chunk, IsCancelled, Out))
			{
				return true;
			}
			Error = TEXT("Cannot locate the cooked host material export in IoStore: ") + Name;
			return false;
		}
	}
	if (!ReadPak(Program, IsCancelled, Out))
	{
		Error = TEXT("Cannot locate the cooked host material export in Pak: ") + Name;
		return false;
	}
	return true;
}
} // namespace ModContent::MaterialMaps
