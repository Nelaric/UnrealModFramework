// Copyright (c) 2026 Nelaric Contributors
/** @file ModZenWriter.cpp
 * @brief Links a cooked object graph to the runtime Zen loader format.
 * @details Part of ModContentWriter. Uses public Core and CoreUObject
 * serializers and the host's object versions.
 */
#include "Package/ModZenWriter.h"

#include "Containers/ModIoStoreWriter.h"
#include "Hash/CityHash.h"
#include "Misc/PackageName.h"
#include "Package/ModPackageLinker.h"
#include "Serialization/AsyncLoading2.h"
#include "Serialization/BulkData.h"
#include "Serialization/MemoryWriter.h"
#include "UObject/NameBatchSerialization.h"

namespace ModContent
{
namespace Zen
{
/// Local tables stay in the same index space as the linked export streams.
struct FTables
{
	TArray<FDisplayNameEntryId> Names;
	FMappedName PackageName;
	FZenPackageImportedPackageNamesContainer ImportedNames;
	TArray<uint64> ImportedHashes;
	TArray<FPackageObjectIndex> Imports;
	TArray<FExportMapEntry> Exports;
	TArray<FExportBundleEntry> Commands;
	TArray<FDependencyBundleHeader> DependencyHeaders;
	TArray<FDependencyBundleEntry> Dependencies;
};

// The scope of a public export hash is one package. The path starts at the
// first object, includes outer objects and has no leading slash.
uint64 PublicHash(const FString& RelativePath)
{
	return CityHash64(reinterpret_cast<const char*>(*RelativePath), uint32(RelativePath.Len() * sizeof(TCHAR)));
}

// Walk the linked outer chain iteratively. Imported objects terminate at a
// package import. Local objects normally terminate at the owning package.
bool SplitPath(const FLinkedPackage& Package, FPackageIndex Object, FName& Root, FString& RelativePath)
{
	TArray<FName, TInlineAllocator<8>> Parts;
	while (!Object.IsNull())
	{
		if (Parts.Num() == 256)
		{
			return false;
		}
		if (Object.IsImport())
		{
			const FObjectImport& Import = Package.Imports[Object.ToImport()];
			if (Import.OuterIndex.IsNull())
			{
				Root = Import.ObjectName;
				break;
			}
			if (!Import.OuterIndex.IsImport())
			{
				return false;
			}
			Parts.Add(Import.ObjectName);
			Object = Import.OuterIndex;
		}
		else
		{
			const FObjectExport& Export = Package.Exports[Object.ToExport()];
			Parts.Add(Export.ObjectName);
			Object = Export.OuterIndex;
		}
	}
	for (int32 Index = Parts.Num() - 1; Index >= 0; --Index)
	{
		if (!RelativePath.IsEmpty())
		{
			RelativePath.AppendChar(TEXT('/'));
		}
		Parts[Index].AppendString(RelativePath);
	}
	RelativePath.ToLowerInline();
	return true;
}

bool BuildImports(const FLinkedPackage& Package, FTables& Tables, FZenPackageImage& Image)
{
	// Store entries and package metadata must use exactly the same ordering.
	TMap<FPackageId, FName> PackageNames;
	for (const FObjectImport& Import : Package.Imports)
	{
		if (!Import.OuterIndex.IsNull() || FPackageName::IsScriptPackage(Import.ObjectName.ToString()))
		{
			continue;
		}
		const FPackageId Id = FPackageId::FromName(Import.ObjectName);
		if (PackageNames.FindOrAdd(Id, Import.ObjectName) != Import.ObjectName)
		{
			return false;
		}
	}
	PackageNames.GetKeys(Image.ImportedPackages);
	Image.ImportedPackages.Sort();
	TMap<FName, int32> PackageIndices;
	for (FPackageId Id : Image.ImportedPackages)
	{
		const FName Name = PackageNames.FindChecked(Id);
		PackageIndices.Add(Name, Tables.ImportedNames.Names.Add(Name));
	}

	Tables.Imports.SetNum(Package.Imports.Num());
	for (int32 Index = 0; Index < Package.Imports.Num(); ++Index)
	{
		FString RelativePath;
		FName Root;
		if (!SplitPath(Package, FPackageIndex::FromImport(Index), Root, RelativePath) || Root.IsNone())
		{
			return false;
		}
		FString RootPath = Root.ToString();
		if (FPackageName::IsScriptPackage(RootPath))
		{
			if (!RelativePath.IsEmpty())
			{
				RootPath.AppendChar(TEXT('/'));
				RootPath.Append(RelativePath);
			}
			Tables.Imports[Index] = FPackageObjectIndex::FromScriptPath(RootPath);
		}
		else if (!RelativePath.IsEmpty())
		{
			const uint64 Hash = PublicHash(RelativePath);
			const int32* Rank = PackageIndices.Find(Root);
			if (!Rank || Hash == 0)
			{
				return false;
			}
			const FPackageImportReference Reference(*Rank, Tables.ImportedHashes.Add(Hash));
			Tables.Imports[Index] = FPackageObjectIndex::FromPackageImportRef(Reference);
		}
		// A non-script package root contributes a package ID only. Its local
		// import slot stays null so all subsequent payload indices are stable.
	}

	TSet<FPackageId> SoftIds;
	for (FName Name : Package.SoftReferences)
	{
		if (!Name.IsNone() && !FPackageName::IsScriptPackage(Name.ToString()))
		{
			SoftIds.Add(FPackageId::FromName(Name));
		}
	}
	Image.SoftReferences = SoftIds.Array();
	Image.SoftReferences.Sort();
	return true;
}

bool BuildExports(const FLinkedPackage& Package, FTables& Tables)
{
	// Never collapse names from the payload. Header-only names may be added
	// at the end, and use the same display entry for every number suffix.
	TMap<FDisplayNameEntryId, int32> NameIndices;
	for (FName Name : Package.Names)
	{
		const FDisplayNameEntryId Id(Name);
		NameIndices.Add(Id, Tables.Names.Add(Id));
	}
	auto MapName = [&](FName Name)
	{
		const FDisplayNameEntryId Id(Name);
		int32& Index = NameIndices.FindOrAdd(Id, INDEX_NONE);
		if (Index == INDEX_NONE)
		{
			Index = Tables.Names.Add(Id);
		}
		return FMappedName::Create(Index, Name.GetNumber(), FMappedName::EType::Package);
	};
	auto MapIndex = [&](FPackageIndex Index)
	{
		if (Index.IsImport())
		{
			return Tables.Imports[Index.ToImport()];
		}
		return Index.IsExport() ? FPackageObjectIndex::FromExportIndex(Index.ToExport()) : FPackageObjectIndex();
	};

	Tables.PackageName = MapName(FName(*Package.PackageName));
	TSet<uint64> PublicHashes;
	for (int32 Index = 0; Index < Package.Exports.Num(); ++Index)
	{
		const FObjectExport& Source = Package.Exports[Index];
		FExportMapEntry& Entry = Tables.Exports.AddDefaulted_GetRef();
		Entry.ObjectName = MapName(Source.ObjectName);
		Entry.CookedSerialOffset = Source.SerialOffset;
		Entry.CookedSerialSize = Source.SerialSize;
		Entry.OuterIndex = MapIndex(Source.OuterIndex);
		Entry.ClassIndex = MapIndex(Source.ClassIndex);
		Entry.SuperIndex = MapIndex(Source.SuperIndex);
		Entry.TemplateIndex = MapIndex(Source.TemplateIndex);
		Entry.ObjectFlags = Source.ObjectFlags & RF_Load;
		if (Entry.TemplateIndex.IsNull() || (Entry.ClassIndex.IsNull() && !Source.ClassIndex.IsNull()) ||
		    (Entry.OuterIndex.IsNull() && !Source.OuterIndex.IsNull()) ||
		    (Entry.SuperIndex.IsNull() && !Source.SuperIndex.IsNull()) ||
		    (Source.bNotForClient && Source.bNotForServer))
		{
			return false;
		}
		if (Source.bNotForClient)
		{
			Entry.FilterFlags = EExportFilterFlags::NotForClient;
		}
		else if (Source.bNotForServer)
		{
			Entry.FilterFlags = EExportFilterFlags::NotForServer;
		}
		Entry.PublicExportHash = 0;
		if (EnumHasAnyFlags(Entry.ObjectFlags, RF_Public) || Source.bGeneratePublicHash)
		{
			FString Path;
			FName Root;
			if (!SplitPath(Package, FPackageIndex::FromExport(Index), Root, Path) || Path.IsEmpty())
			{
				return false;
			}
			Entry.PublicExportHash = PublicHash(Path);
			if (Entry.PublicExportHash == 0 || PublicHashes.Contains(Entry.PublicExportHash))
			{
				return false;
			}
			PublicHashes.Add(Entry.PublicExportHash);
		}
	}
	return true;
}

// Every export owns two commands. The implicit create-before-serialize
// edge affects the load order but has no entry in the dependency table.
bool BuildCommands(const FLinkedPackage& Package, FTables& Tables)
{
	constexpr int32 Create = FExportBundleEntry::ExportCommandType_Create;
	constexpr int32 Serialize = FExportBundleEntry::ExportCommandType_Serialize;
	constexpr int32 Phases = FExportBundleEntry::ExportCommandType_Count;
	static_assert(Create == 0 && Serialize == 1 && Phases == 2);

	struct FNode
	{
		int32 Pending = 0;
		TArray<int32> Dependents;
	};
	TArray<FNode> Graph;
	Graph.SetNum(Package.Exports.Num() * Phases);
	auto AddEdge = [&](int32 From, int32 To)
	{
		Graph[From].Dependents.Add(To);
		++Graph[To].Pending;
	};

	for (int32 Index = 0; Index < Package.Exports.Num(); ++Index)
	{
		const FObjectExport& Export = Package.Exports[Index];
		const int32 Base = Index * Phases;
		AddEdge(Base + Create, Base + Serialize);
		FDependencyBundleHeader& Header = Tables.DependencyHeaders.AddDefaulted_GetRef();
		const int32 Start = Tables.Dependencies.Num();
		// Legacy groups run in the reverse of the Zen [consumer][prerequisite]
		// order. Walk the ranges backwards but keep each range in source order.
		const int32 Counts[Phases][Phases] = {
		    {Export.CreateBeforeCreateDependencies, Export.SerializationBeforeCreateDependencies},
		    {Export.CreateBeforeSerializationDependencies, Export.SerializationBeforeSerializationDependencies}};
		int32 End = Export.FirstExportDependency + Counts[0][0] + Counts[0][1] + Counts[1][0] + Counts[1][1];
		for (int32 Consumer = 0; Consumer < Phases; ++Consumer)
		{
			for (int32 Required = 0; Required < Phases; ++Required)
			{
				const int32 First = End - Counts[Consumer][Required];
				const int32 Before = Tables.Dependencies.Num();
				for (int32 Dep = First; Dep < End; ++Dep)
				{
					const FPackageIndex Object = Package.Dependencies[Dep];
					if (Object.IsExport())
					{
						AddEdge(Object.ToExport() * Phases + Required, Base + Consumer);
					}
					else if (!Object.IsImport() || !Tables.Imports[Object.ToImport()].IsPackageImport())
					{
						// Script objects are resolved by the host's global script table.
						// Package roots have no individual export to create or serialize.
						continue;
					}
					Tables.Dependencies.Add(FDependencyBundleEntry{Object});
				}
				Header.EntryCount[Consumer][Required] = Tables.Dependencies.Num() - Before;
				End = First;
			}
		}
		Header.FirstEntryIndex = Start == Tables.Dependencies.Num() ? INDEX_NONE : Start;
	}

	// The command array doubles as a FIFO. Feeding it in export order yields
	// a reproducible topological ordering without recursion into Mod data.
	auto Enqueue = [&](int32 Node)
	{ Tables.Commands.Add(FExportBundleEntry{uint32(Node / Phases), uint32(Node % Phases)}); };
	Tables.Commands.Reserve(Graph.Num());
	for (int32 Node = 0; Node < Graph.Num(); ++Node)
	{
		if (Graph[Node].Pending == 0)
		{
			Enqueue(Node);
		}
	}
	for (int32 Cursor = 0; Cursor < Tables.Commands.Num(); ++Cursor)
	{
		const FExportBundleEntry Command = Tables.Commands[Cursor];
		for (int32 Node : Graph[Command.LocalExportIndex * Phases + Command.CommandType].Dependents)
		{
			if (--Graph[Node].Pending == 0)
			{
				Enqueue(Node);
			}
		}
	}
	return Tables.Commands.Num() == Graph.Num();
}

// A header may be larger than its export data. Check an upper bound before
// entering FMemoryWriter, whose signed 32-bit limit is a fatal condition.
bool FitsPackage(const FLinkedPackage& Package)
{
	// Include fixed summaries, version metadata, name batch headers, alignment
	// and any names added exclusively for the Zen header.
	int64 Size = 512 + int64(Package.Payload.Num()) + int64(Package.PackageName.Len()) * sizeof(TCHAR);
	Size += 20LL * Package.CustomVersions.GetAllVersions().Num();
	Size += int64(sizeof(FBulkDataMapEntry)) * Package.Resources.Num();
	Size += int64(sizeof(FDependencyBundleEntry)) * Package.Dependencies.Num();
	// Name batches reserve 40 bytes per name in their staging buffer.
	auto NameBudget = [](FName Name) { return 40LL + Name.GetStringLength() * sizeof(TCHAR); };
	for (FName Name : Package.Names)
	{
		Size += NameBudget(Name);
	}
	for (const FObjectImport& Import : Package.Imports)
	{
		Size += sizeof(FPackageObjectIndex) + sizeof(uint64) + sizeof(int32) + NameBudget(Import.ObjectName);
	}
	for (const FObjectExport& Export : Package.Exports)
	{
		Size += sizeof(FExportMapEntry) + sizeof(FDependencyBundleHeader) + 2 * sizeof(FExportBundleEntry) +
		        NameBudget(Export.ObjectName);
	}
	return Size < MAX_int32;
}

bool WriteBulkMap(const FLinkedPackage& Package, FArchive& Writer)
{
	// Zen stores the amount of padding itself as a uint64, followed by the
	// padding, the table size in bytes, and then the 8-byte aligned entries.
	uint64 Padding = (8 - (Writer.Tell() % 8)) % 8;
	uint64 Zero = 0;
	int64 Size = int64(Package.Resources.Num()) * sizeof(FBulkDataMapEntry);
	Writer << Padding;
	Writer.Serialize(&Zero, Padding);
	Writer << Size;
	const int64 TableStart = Writer.Tell();
	for (const FObjectDataResource& Source : Package.Resources)
	{
		// IoDispatcher consumes uncompressed resources in this map. This
		// linker owns one ordinary external bulk chunk per package.
		constexpr uint32 Unsupported = BULKDATA_SerializeCompressed | BULKDATA_DuplicateNonOptionalPayload |
		                               BULKDATA_OptionalPayload | BULKDATA_MemoryMappedPayload;
		if (Source.SerialSize != Source.RawSize || Source.SerialSize < 0 ||
		    (Source.LegacyBulkDataFlags & Unsupported) != 0 || !Source.CookedIndex.IsDefault())
		{
			return false;
		}
		if ((Source.LegacyBulkDataFlags & BULKDATA_PayloadAtEndOfFile) != 0 &&
		    (Source.SerialOffset < 0 || Source.SerialOffset > Package.Bulk.Num() - Source.SerialSize))
		{
			return false;
		}
		FBulkDataMapEntry Entry;
		Entry.SerialOffset = Source.SerialOffset;
		Entry.SerialSize = Source.SerialSize;
		Entry.DuplicateSerialOffset = Source.DuplicateSerialOffset;
		Entry.CookedIndex = Source.CookedIndex;
		Entry.Flags = Source.LegacyBulkDataFlags;
		Writer << Entry;
	}
	return Writer.Tell() - TableStart == Size;
}

bool WriteImage(const FLinkedPackage& Package, FTables& Tables, TArray<uint8>& Bytes)
{
#if ALLOW_NAME_BATCH_SAVING
	FMemoryWriter Writer(Bytes, true);
	FZenPackageSummary Summary{};
	Summary.bHasVersioningInfo = 1;
	Summary.Name = Tables.PackageName;
	Summary.PackageFlags = Package.PackageFlags;
	Summary.CookedHeaderSize = Package.CookedHeaderSize;
	Writer.Serialize(&Summary, sizeof(Summary));

	FZenPackageVersioningInfo Versions;
	Versions.ZenVersion = EZenPackageVersion::ExportDependencies;
	Versions.PackageVersion = GPackageFileUEVersion;
	Versions.LicenseeVersion = GPackageFileLicenseeUEVersion;
	Versions.CustomVersions = Package.CustomVersions;
	Versions.CustomVersions.SortByKey();
	Writer << Versions;

	const int64 CellOffsetsPosition = Writer.Tell();
	FZenPackageCellOffsets Cells{};
	Writer.Serialize(&Cells, sizeof(Cells));
	SaveNameBatch(Tables.Names, Writer);
	if (!WriteBulkMap(Package, Writer))
	{
		return false;
	}

	// Tables are offset delimited. TArray serialization would add an invalid
	// count prefix to each range. Use the public serializers for each entry.
	auto WriteTable = [&](auto& Entries)
	{
		const int32 Offset = int32(Writer.Tell());
		for (auto& Entry : Entries)
		{
			Writer << Entry;
		}
		// AsyncLoading2 maps these bytes as an array of native records. A
		// different wire stride would change the inferred number of records.
		if (Writer.Tell() - Offset != int64(Entries.Num()) * int64(sizeof(Entries[0])))
		{
			Writer.SetError();
		}
		return Offset;
	};
	Summary.ImportedPublicExportHashesOffset = WriteTable(Tables.ImportedHashes);
	Summary.ImportMapOffset = WriteTable(Tables.Imports);
	Summary.ExportMapOffset = WriteTable(Tables.Exports);
	// No Verse cells. Both ranges are empty at the start of the commands.
	Cells.CellImportMapOffset = Cells.CellExportMapOffset = int32(Writer.Tell());
	Summary.ExportBundleEntriesOffset = WriteTable(Tables.Commands);
	Summary.DependencyBundleHeadersOffset = WriteTable(Tables.DependencyHeaders);
	Summary.DependencyBundleEntriesOffset = WriteTable(Tables.Dependencies);
	Summary.ImportedPackageNamesOffset = int32(Writer.Tell());
	Writer << Tables.ImportedNames;
	Summary.HeaderSize = uint32(Writer.Tell());

	Writer.Seek(0);
	Writer.Serialize(&Summary, sizeof(Summary));
	Writer.Seek(CellOffsetsPosition);
	Writer.Serialize(&Cells, sizeof(Cells));
	if (Writer.IsError() || !Writer.Close())
	{
		return false;
	}
	Bytes.Append(Package.Payload);
	return true;
#else
	return false;
#endif
}
} // namespace Zen

bool WriteZenPackage(const FLinkedPackage& Package, const FString& RelativePath, FZenPackageImage& OutImage,
                     FString& OutError)
{
	auto Fail = [&](const TCHAR* Reason)
	{
		OutError = FString::Printf(TEXT("Zen package '%s' failed to link. %s"), *Package.PackageName, Reason);
		return false;
	};
	if (EZenPackageVersion::Latest != EZenPackageVersion::ExportDependencies ||
	    GPackageFileUEVersion < EUnrealEngineObjectUE5Version::VERSE_CELLS)
	{
		return Fail(TEXT("The host requires a different Zen header protocol."));
	}
	if (Package.Exports.IsEmpty() || Package.PackageName.Len() >= NAME_SIZE || !Zen::FitsPackage(Package))
	{
		return Fail(TEXT("The package is empty or exceeds Zen format limits."));
	}

	FZenPackageImage Image;
	Image.PackageName = Package.PackageName;
	Image.RelativePath = RelativePath;
	Zen::FTables Tables;
	if (!Zen::BuildImports(Package, Tables, Image))
	{
		return Fail(TEXT("An import has no unique package or public object identity."));
	}
	if (!Zen::BuildExports(Package, Tables))
	{
		return Fail(TEXT("An export has an invalid reference, filter or public hash."));
	}
	if (!Zen::BuildCommands(Package, Tables))
	{
		return Fail(TEXT("The create and serialize commands form a dependency cycle."));
	}
	if (!Zen::WriteImage(Package, Tables, Image.Bytes))
	{
		return Fail(TEXT("The host could not encode the name, bulk or export tables."));
	}
	OutImage = MoveTemp(Image);
	return true;
}
} // namespace ModContent
