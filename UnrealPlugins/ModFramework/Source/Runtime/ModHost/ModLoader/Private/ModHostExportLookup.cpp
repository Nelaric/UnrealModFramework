// Copyright (c) 2026 Nelaric Contributors
/** @file ModHostExportLookup.cpp
 * @brief Verifies package-local classes, defaults and nested host exports.
 */
#include "ModHostExportLookup.h"

#include "HAL/Event.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformProperties.h"
#include "Hash/CityHash.h"
#include "IO/IoDispatcher.h"
#include "IO/PackageStore.h"
#include "Misc/PackageName.h"
#include "Serialization/AsyncLoading2.h"
#include "Serialization/MemoryReader.h"
#include "UObject/ObjectResource.h"
#include "UObject/PackageFileSummary.h"

namespace Mod::Loader::Private::HostObjects
{
namespace
{
constexpr int32 MaxHeader = 16 * 1024 * 1024;
constexpr int32 MaxRecords = 262144;

// Native imports are keyed by a package ID and a lower-case path hash.
// Include every outer component, even for a CDO's instanced template.
uint64 ExportHash(FString Relative)
{
	for (TCHAR& Ch : Relative)
	{
		Ch = Ch == TEXT('.') || Ch == TEXT(':') ? TEXT('/') : FChar::ToLower(Ch);
	}
	return CityHash64(reinterpret_cast<const char*>(*Relative), uint32(Relative.Len() * sizeof(TCHAR)));
}

bool ReadChunk(FIoChunkId Chunk, uint32 Size, FPreparationBudget Budget, TArray<uint8>& Bytes)
{
	if (Budget.IsExpired() || !Size || Size > MaxHeader)
	{
		return false;
	}
	FEventRef Done;
	FIoBatch Batch = FIoDispatcher::Get().NewBatch();
	FIoRequest Request = Batch.Read(Chunk, FIoReadOptions(0, Size), IoDispatcherPriority_Medium);
	Batch.IssueAndTriggerEvent(Done.Get());
	while (!Done->Wait(20))
	{
		if (Budget.IsExpired())
		{
			Request.Cancel();
			// Do not recycle the event while the dispatcher can signal it.
			Done->Wait();
			return false;
		}
	}
	const FIoBuffer* Buffer = Request.GetResult();
	if (!Buffer || Buffer->DataSize() != Size || Budget.IsExpired())
	{
		return false;
	}
	Bytes.Reset();
	Bytes.Append(Buffer->Data(), int32(Size));
	return true;
}

struct FZenExports
{
	TArray<FPackageId> Packages;
	TArray<uint64> Hashes;
	TArray<FExportMapEntry> Entries;
	TMap<uint64, int32> Public;

	bool Decode(FPackageId Id, int64& Remaining, FPreparationBudget Budget)
	{
		const FIoChunkId Chunk = CreateIoChunkId(Id.Value(), 0, EIoChunkType::ExportBundleData);
		TArray<uint8> Header;
		if (!ReadChunk(Chunk, sizeof(FZenPackageSummary), Budget, Header))
		{
			return false;
		}
		FZenPackageSummary Summary;
		FMemory::Memcpy(&Summary, Header.GetData(), sizeof(Summary));
		if (Summary.bHasVersioningInfo > 1 || !(Summary.PackageFlags & PKG_Cooked) ||
		    Summary.HeaderSize < sizeof(Summary) || Summary.HeaderSize > Remaining ||
		    !ReadChunk(Chunk, Summary.HeaderSize, Budget, Header) ||
		    FMemory::Memcmp(&Summary, Header.GetData(), sizeof(Summary)))
		{
			return false;
		}
		Remaining -= Summary.HeaderSize;
		FMemoryReader Reader(Header, true);
		Reader.ArMaxSerializeSize = MaxHeader;
		Reader.Seek(sizeof(Summary));
		if (Summary.bHasVersioningInfo)
		{
			FZenPackageVersioningInfo Versions;
			Reader << Versions;
			if (Reader.IsError() || Versions.ZenVersion != EZenPackageVersion::Latest)
			{
				return false;
			}
		}
		FZenPackageCellOffsets Cells{};
		Reader << Cells.CellImportMapOffset << Cells.CellExportMapOffset;
		if (Reader.IsError() || Summary.ImportedPublicExportHashesOffset < Reader.Tell() ||
		    Summary.ImportedPublicExportHashesOffset > Summary.ImportMapOffset ||
		    Summary.ImportMapOffset > Summary.ExportMapOffset || Summary.ExportMapOffset > Cells.CellImportMapOffset ||
		    Cells.CellImportMapOffset > Cells.CellExportMapOffset ||
		    Cells.CellExportMapOffset > Summary.ExportBundleEntriesOffset ||
		    Summary.ExportBundleEntriesOffset > Header.Num())
		{
			return false;
		}
		const int32 HashBytes = Summary.ImportMapOffset - Summary.ImportedPublicExportHashesOffset;
		const int32 ExportBytes = Cells.CellImportMapOffset - Summary.ExportMapOffset;
		constexpr int32 Stride = sizeof(FExportMapEntry);
		if (HashBytes % 8 || HashBytes / 8 > MaxRecords || ExportBytes % Stride || ExportBytes / Stride > MaxRecords)
		{
			return false;
		}
		if (HashBytes)
		{
			Hashes.SetNumUninitialized(HashBytes / 8);
			FMemory::Memcpy(Hashes.GetData(), Header.GetData() + Summary.ImportedPublicExportHashesOffset, HashBytes);
		}
		if (ExportBytes)
		{
			Entries.SetNum(ExportBytes / Stride);
			FMemory::Memcpy(Entries.GetData(), Header.GetData() + Summary.ExportMapOffset, ExportBytes);
		}
		for (int32 I = 0; I < Entries.Num(); ++I)
		{
			if ((I % 1024 == 0) && Budget.IsExpired())
			{
				return false;
			}
			const uint64 Key = Entries[I].PublicExportHash;
			if (Key)
			{
				if (Public.Contains(Key))
				{
					return false;
				}
				Public.Add(Key, I);
			}
		}
		return true;
	}

	bool MatchClass(const FString& Package, FPackageObjectIndex Index, const FString& Expected) const
	{
		if (Index.IsScriptImport())
		{
			return Expected.StartsWith(TEXT("/Script/")) && Index == FPackageObjectIndex::FromScriptPath(Expected);
		}
		FString ClassPackage, ClassName;
		if (!Expected.Split(TEXT("."), &ClassPackage, &ClassName) || ClassPackage.StartsWith(TEXT("/Script/")))
		{
			return false;
		}
		const uint64 Hash = ExportHash(ClassName);
		if (Index.IsExport())
		{
			const int32* Export = Public.Find(Hash);
			return Export && uint64(*Export) == Index.Value() && Entries[*Export].OuterIndex.IsNull() &&
			       Package.Equals(ClassPackage, ESearchCase::IgnoreCase);
		}
		if (!Index.IsPackageImport())
		{
			return false;
		}
		const auto Ref = Index.ToPackageImportRef();
		const uint32 Owner = Ref.GetImportedPackageIndex();
		const uint32 Object = Ref.GetImportedPublicExportHashIndex();
		return Owner < uint32(Packages.Num()) && Object < uint32(Hashes.Num()) &&
		       Packages[Owner] == FPackageId::FromName(FName(*ClassPackage)) && Hashes[Object] == Hash;
	}

	bool Match(const FString& Package, const FHostExportQuery& Query) const
	{
		const int32* Slot = Public.Find(ExportHash(Query.RelativePath));
		if (!Slot)
		{
			return true;
		}
		const FExportMapEntry& Entry = Entries[*Slot];
		if (Entry.OuterIndex.IsNull() == Query.RelativePath.Contains(TEXT(":")) || (Entry.ObjectFlags & RF_Transient) ||
		    !MatchClass(Package, Entry.ClassIndex, Query.Binding.ClassPath))
		{
			return false;
		}
		Query.Binding.bVerifiedExport = true;
		return true;
	}
};

// Legacy package headers encode names with a local index and a number.
class FLegacyReader final : public FMemoryReader
{
public:
	explicit FLegacyReader(const TArray<uint8>& Bytes) : FMemoryReader(Bytes, true)
	{
		ArMaxSerializeSize = MaxHeader;
	}

	using FMemoryReader::operator<<;

	FArchive& operator<<(FName& Name) override
	{
		int32 Index = INDEX_NONE;
		int32 Number = 0;
		*this << Index << Number;
		if (IsError() || !Names.IsValidIndex(Index) || Number < 0)
		{
			SetError();
			return *this;
		}
		Name = FName(Names[Index], Number);
		return *this;
	}

	bool Decode(const FPackageFileSummary& Summary, FPreparationBudget Budget)
	{
		if (Summary.NameCount <= 0 || Summary.NameCount > MaxRecords || Summary.NameOffset <= 0 ||
		    Summary.NameOffset >= TotalSize() || Summary.ImportCount < 0 || Summary.ImportCount > MaxRecords ||
		    Summary.ImportOffset < 0 || Summary.ImportOffset > TotalSize() || Summary.ExportCount <= 0 ||
		    Summary.ExportCount > MaxRecords || Summary.ExportOffset <= 0 || Summary.ExportOffset >= TotalSize())
		{
			return false;
		}
		SetUEVer(Summary.GetFileVersionUE());
		SetLicenseeUEVer(Summary.GetFileVersionLicenseeUE());
		SetCustomVersions(Summary.GetCustomVersionContainer());
		SetFilterEditorOnly((Summary.GetPackageFlags() & PKG_FilterEditorOnly) != 0);
		SetUseUnversionedPropertySerialization((Summary.GetPackageFlags() & PKG_UnversionedProperties) != 0);
		Seek(Summary.NameOffset);
		Names.Reserve(Summary.NameCount);
		for (int32 I = 0; I < Summary.NameCount; ++I)
		{
			FNameEntrySerialized Entry(ENAME_LinkerConstructor);
			*this << Entry;
			if (IsError() || (I % 1024 == 0 && Budget.IsExpired()))
			{
				return false;
			}
			Names.Add(FName(Entry));
		}
		Seek(Summary.ImportOffset);
		Imports.SetNum(Summary.ImportCount);
		for (FObjectImport& Import : Imports)
		{
			*this << Import;
			if (IsError() || Budget.IsExpired())
			{
				return false;
			}
		}
		Seek(Summary.ExportOffset);
		Exports.SetNum(Summary.ExportCount);
		for (int32 I = 0; I < Exports.Num(); ++I)
		{
			FObjectExport& Export = Exports[I];
			*this << Export;
			if (IsError() || Budget.IsExpired())
			{
				return false;
			}
			if (Export.OuterIndex.IsImport() || Export.ObjectName.IsNone())
			{
				continue;
			}
			const int32 Outer = Export.OuterIndex.IsNull() ? INDEX_NONE : Export.OuterIndex.ToExport();
			const TPair<int32, FName> Key(Outer, Export.ObjectName);
			if (Lookup.Contains(Key))
			{
				return false;
			}
			Lookup.Add(Key, I);
		}
		return true;
	}

	bool Match(const FString& Package, const FHostExportQuery& Query) const
	{
		int32 Parent = INDEX_NONE;
		int32 Begin = 0;
		const FString& Path = Query.RelativePath;
		for (int32 I = 0; I <= Path.Len(); ++I)
		{
			if (I < Path.Len() && Path[I] != TEXT(':') && Path[I] != TEXT('.'))
			{
				continue;
			}
			const FName Name(*Path.Mid(Begin, I - Begin), FNAME_Find);
			const int32* Index = Lookup.Find(TPair<int32, FName>(Parent, Name));
			if (!Index)
			{
				return true;
			}
			Parent = *Index;
			Begin = I + 1;
		}
		if (!Exports.IsValidIndex(Parent))
		{
			return false;
		}
		const FObjectExport& Export = Exports[Parent];
		if (Export.ObjectFlags & RF_Transient)
		{
			return false;
		}
		const FPackageIndex Type = Export.ClassIndex;
		FString Actual;
		if (Type.IsExport() && Exports.IsValidIndex(Type.ToExport()) && Exports[Type.ToExport()].OuterIndex.IsNull())
		{
			Actual = Package + TEXT(".") + Exports[Type.ToExport()].ObjectName.ToString();
		}
		else if (Type.IsImport() && Imports.IsValidIndex(Type.ToImport()))
		{
			const FObjectImport& Class = Imports[Type.ToImport()];
			if (Class.OuterIndex.IsImport() && Imports.IsValidIndex(Class.OuterIndex.ToImport()))
			{
				const FObjectImport& Module = Imports[Class.OuterIndex.ToImport()];
				if (Module.OuterIndex.IsNull() && Module.ClassName == NAME_Package)
				{
					Actual = Module.ObjectName.ToString() + TEXT(".") + Class.ObjectName.ToString();
				}
			}
		}
		else if (Type.IsNull())
		{
			Actual = TEXT("/Script/CoreUObject.Class");
		}
		if (!Actual.Equals(Query.Binding.ClassPath, ESearchCase::IgnoreCase))
		{
			return false;
		}
		Query.Binding.bVerifiedExport = (Export.ObjectFlags & RF_Public) != 0;
		return true;
	}

private:
	TArray<FName> Names;
	TArray<FObjectImport> Imports;
	TArray<FObjectExport> Exports;
	TMap<TPair<int32, FName>, int32> Lookup;
};

template <class Table>
bool MatchExports(const Table& Exports, const FString& Path, TConstArrayView<FHostExportQuery> Queries,
                  FPreparationBudget Budget, FString& Error)
{
	for (const FHostExportQuery& Query : Queries)
	{
		if (Budget.IsExpired() || !Exports.Match(Path, Query))
		{
			Error = TEXT("Cannot verify installed export ") + Path + TEXT(".") + Query.RelativePath +
			        TEXT(" of type ") + Query.Binding.ClassPath;
			return false;
		}
	}
	return true;
}

bool ReadLegacy(const FString& Package, TConstArrayView<FHostExportQuery> Queries, int64& Remaining,
                FPreparationBudget Budget, FString& Error)
{
	FString Filename;
	if (!FPackageName::DoesPackageExist(Package, &Filename, false) || Filename.IsEmpty())
	{
		return true;
	}
	TUniquePtr<FArchive> File(IFileManager::Get().CreateFileReader(*Filename));
	if (!File)
	{
		return true;
	}
	File->ArMaxSerializeSize = MaxHeader;
	FPackageFileSummary Summary;
	*File << Summary;
	if (File->IsError() || Summary.Tag != PACKAGE_FILE_TAG || Summary.TotalHeaderSize < File->Tell() ||
	    Summary.TotalHeaderSize > File->TotalSize() || Summary.TotalHeaderSize > MaxHeader ||
	    Summary.TotalHeaderSize > Remaining || Budget.IsExpired() ||
	    (FPlatformProperties::RequiresCookedData() && !(Summary.GetPackageFlags() & PKG_Cooked)) ||
	    (!Summary.PackageName.IsEmpty() && Summary.PackageName != TEXT("None") &&
	     !Summary.PackageName.Equals(Package, ESearchCase::IgnoreCase)))
	{
		Error = TEXT("Invalid or oversized installed package header: ") + Package;
		return false;
	}
	Remaining -= Summary.TotalHeaderSize;
	TArray<uint8> Header;
	Header.SetNumUninitialized(Summary.TotalHeaderSize);
	File->Seek(0);
	File->Serialize(Header.GetData(), Header.Num());
	FLegacyReader Reader(Header);
	if (File->IsError() || !Reader.Decode(Summary, Budget))
	{
		Error = TEXT("Cannot read installed object table: ") + Package;
		return false;
	}
	return MatchExports(Reader, Package, Queries, Budget, Error);
}
} // namespace

bool LookupHostExports(const FString& Package, EBackend Backend, TConstArrayView<FHostExportQuery> Queries,
                       int64& Remaining, FPreparationBudget Budget, FString& Error)
{
	if (Backend == EBackend::IoStore && FIoDispatcher::IsInitialized())
	{
		const FName Name(*Package);
		const FPackageId Id = FPackageId::FromName(Name);
		FZenExports Table;
		bool bInstalled = false;
		{
			// Copy any borrowed package IDs before releasing the read
			// scope. Do not hold the store lock while issuing IO.
			FPackageStore& Store = FPackageStore::Get();
			FPackageStoreReadScope Scope(Store);
			FPackageStoreEntry Entry;
			FName Source;
			FPackageId Destination;
			if (Store.GetPackageRedirectInfo(Id, Source, Destination))
			{
				Error = TEXT("Redirected installed package: ") + Package;
				return false;
			}
			bInstalled = Store.GetPackageStoreEntry(Id, Name, Entry) == EPackageStoreEntryStatus::Ok;
			if (bInstalled)
			{
				if (Entry.ImportedPackageIds.Num() > MaxRecords)
				{
					Error = TEXT("Oversized installed package import table: ") + Package;
					return false;
				}
				Table.Packages.Append(Entry.ImportedPackageIds.GetData(), Entry.ImportedPackageIds.Num());
			}
		}
		if (bInstalled)
		{
			if (!Table.Decode(Id, Remaining, Budget))
			{
				Error = TEXT("Cannot read installed Zen export table: ") + Package;
				return false;
			}
			return MatchExports(Table, Package, Queries, Budget, Error);
		}
		if (FPlatformProperties::RequiresCookedData())
		{
			Error = TEXT("Missing installed Zen package: ") + Package;
			return false;
		}
	}
	return ReadLegacy(Package, Queries, Remaining, Budget, Error);
}
} // namespace Mod::Loader::Private::HostObjects
