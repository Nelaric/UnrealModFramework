// Copyright (c) 2026 Nelaric Contributors
/** @file ModNiagaraScriptData.cpp
 * @brief Resolves nested Niagara scripts in cooked Pak and Zen packages.
 */
#include "ModNiagaraScriptData.h"

#include "HAL/Event.h"
#include "HAL/PlatformFile.h"
#include "HAL/PlatformFileManager.h"
#include "IO/IoDispatcher.h"
#include "IO/PackageStore.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Serialization/AsyncLoading2.h"
#include "Serialization/MemoryReader.h"
#include "UObject/NameBatchSerialization.h"
#include "UObject/ObjectResource.h"
#include "UObject/PackageFileSummary.h"

namespace ModContent::NiagaraMaps
{
namespace ScriptPackages
{
constexpr int32 HeaderLimit = 16 * 1024 * 1024;
constexpr int32 ExportLimit = 64 * 1024 * 1024;
constexpr int32 TableLimit = 65536;

enum class EKind : uint8
{
	Other,
	System,
	Emitter,
	Script
};

/// Both package backends reduce to the same local export tree.
struct FNode
{
	FName Name;
	int32 Parent = INDEX_NONE;
	EKind Kind = EKind::Other;
	EObjectFlags Flags = RF_NoFlags;
	uint64 Offset = 0;
	uint64 Size = 0;
};

struct FQuery
{
	FName Package;
	FName System;
	TArray<FString> Parts;

	// An emitter's generated script is usually private and has no
	// public export hash. Resolve each path component under its owner.
	bool Select(TConstArrayView<FNode> Nodes, uint64 Available, FNode& Out) const
	{
		int32 Parent = INDEX_NONE;
		for (int32 Depth = 0; Depth <= Parts.Num(); ++Depth)
		{
			int32 Selected = INDEX_NONE;
			for (int32 Index = 0; Index < Nodes.Num(); ++Index)
			{
				const FNode& Node = Nodes[Index];
				if (Node.Parent != Parent ||
				    (Depth == 0 ? Node.Name != System
				                : !Node.Name.ToString().Equals(Parts[Depth - 1], ESearchCase::IgnoreCase)))
				{
					continue;
				}
				const EKind Expected = Depth == 0             ? EKind::System
				                       : Depth == Parts.Num() ? EKind::Script
				                                              : EKind::Emitter;
				if (Selected != INDEX_NONE || Node.Kind != Expected || (Depth == 0 && !(Node.Flags & RF_Public)) ||
				    (Node.Flags & (RF_ClassDefaultObject | RF_Transient)) || !Node.Size || Node.Offset > Available ||
				    Node.Size > Available - Node.Offset)
				{
					return false;
				}
				Selected = Index;
			}
			if (Selected == INDEX_NONE)
			{
				return false;
			}
			Parent = Selected;
		}
		const FNode& Target = Nodes[Parent];
		if (Target.Size > ExportLimit)
		{
			return false;
		}
		for (const FNode& Node : Nodes)
		{
			if (&Node != &Target && Node.Size && Node.Offset < Target.Offset + Target.Size &&
			    (Node.Offset >= Target.Offset || Node.Size > Target.Offset - Node.Offset))
			{
				return false;
			}
		}
		Out = Target;
		return true;
	}
};

bool ReadChunk(const FIoChunkId& Chunk, uint64 Offset, uint64 Size, TFunctionRef<bool()> IsCancelled,
               TArray<uint8>& Out)
{
	if (IsCancelled() || !Size || Size > ExportLimit)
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
			// The dispatcher must release the event before it is pooled.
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

// Bound the engine's batch allocation and each separated name before
// interning the display names. The two-byte lengths are big-endian,
// with the high bit indicating UTF-16 rather than narrow characters.
bool ReadZenNames(FMemoryReader& Reader, const TArray<uint8>& Header, int32 Limit, TArray<FName>& Names)
{
	const int64 Start = Reader.Tell();
	uint32 Count = 0, TextBytes = 0;
	Reader << Count << TextBytes;
	if (Reader.IsError() || Count == 0 || Count > TableLimit || Limit > Header.Num() ||
	    Start + 16 + 10 * Count + TextBytes > Limit)
	{
		return false;
	}
	const uint8* Widths = Header.GetData() + Start + 16 + 8 * Count;
	uint32 Total = 0;
	for (uint32 Index = 0; Index < Count; ++Index)
	{
		const uint8 High = Widths[2 * Index];
		const uint32 Length = (uint32(High & 0x7f) << 8) + Widths[2 * Index + 1];
		if (!Length || Length >= NAME_SIZE)
		{
			return false;
		}
		Total += Length * ((High & 0x80) ? 2 : 1);
	}
	if (Total != TextBytes)
	{
		return false;
	}
	Reader.Seek(Start);
	const TArray<FDisplayNameEntryId> Entries = LoadNameBatch(Reader);
	if (Reader.IsError() || Entries.Num() != int32(Count))
	{
		return false;
	}
	Names.Reserve(Entries.Num());
	for (FDisplayNameEntryId Name : Entries)
	{
		Names.Add(Name.ToName(0));
	}
	return true;
}

bool ResolveName(FMappedName Mapped, const TArray<FName>& Names, FName& Out)
{
	if (Mapped.GetType() != FMappedName::EType::Package || Mapped.GetNumber() > MAX_int32 ||
	    !Names.IsValidIndex(int32(Mapped.GetIndex())))
	{
		return false;
	}
	Out = FName(Names[int32(Mapped.GetIndex())], int32(Mapped.GetNumber()));
	return !Out.IsNone();
}

bool DecodeZen(const FQuery& Query, const TArray<uint8>& Header, const FZenPackageSummary& Summary, uint64 Available,
               TArray<FName>& Names, FNode& Target)
{
	FMemoryReader Reader(Header, true);
	Reader.ArMaxSerializeSize = HeaderLimit;
	Reader.Seek(sizeof(FZenPackageSummary));
	if (Summary.bHasVersioningInfo)
	{
		FZenPackageVersioningInfo Versions;
		Reader << Versions;
		if (Reader.IsError() || Versions.PackageVersion != GPackageFileUEVersion ||
		    Versions.LicenseeVersion != GPackageFileLicenseeUEVersion)
		{
			return false;
		}
	}
	FZenPackageCellOffsets Cells{};
	Reader << Cells.CellImportMapOffset << Cells.CellExportMapOffset;
	FName Package;
	if (Reader.IsError() || Summary.ImportedPublicExportHashesOffset < Reader.Tell() ||
	    Summary.ImportedPublicExportHashesOffset > Summary.ImportMapOffset ||
	    Summary.ImportMapOffset > Summary.ExportMapOffset || Summary.ExportMapOffset >= Cells.CellImportMapOffset ||
	    Cells.CellImportMapOffset > Cells.CellExportMapOffset ||
	    Cells.CellExportMapOffset > Summary.ExportBundleEntriesOffset ||
	    Summary.ExportBundleEntriesOffset > Header.Num() ||
	    !ReadZenNames(Reader, Header, Summary.ImportedPublicExportHashesOffset, Names) ||
	    !ResolveName(Summary.Name, Names, Package) || Package != Query.Package)
	{
		return false;
	}
	constexpr int32 Stride = sizeof(FExportMapEntry);
	const int32 Bytes = Cells.CellImportMapOffset - Summary.ExportMapOffset;
	if (Bytes % Stride || Bytes / Stride > TableLimit)
	{
		return false;
	}
	const auto SystemClass = FPackageObjectIndex::FromScriptPath(TEXT("/Script/Niagara.NiagaraSystem"));
	const auto EmitterClass = FPackageObjectIndex::FromScriptPath(TEXT("/Script/Niagara.NiagaraEmitter"));
	const auto ScriptClass = FPackageObjectIndex::FromScriptPath(TEXT("/Script/Niagara.NiagaraScript"));
	TArray<FNode> Nodes;
	Nodes.Reserve(Bytes / Stride);
	for (int32 Offset = Summary.ExportMapOffset; Offset < Cells.CellImportMapOffset; Offset += Stride)
	{
		FExportMapEntry Entry;
		FMemory::Memcpy(&Entry, Header.GetData() + Offset, sizeof(Entry));
		FNode& Node = Nodes.AddDefaulted_GetRef();
		if (!ResolveName(Entry.ObjectName, Names, Node.Name))
		{
			return false;
		}
		if (!Entry.OuterIndex.IsNull())
		{
			if (!Entry.OuterIndex.IsExport() || Entry.OuterIndex.Value() >= uint64(Bytes / Stride))
			{
				return false;
			}
			Node.Parent = int32(Entry.OuterIndex.ToExport());
		}
		Node.Kind = Entry.ClassIndex == ScriptClass    ? EKind::Script
		            : Entry.ClassIndex == EmitterClass ? EKind::Emitter
		            : Entry.ClassIndex == SystemClass  ? EKind::System
		                                               : EKind::Other;
		Node.Flags = Entry.ObjectFlags;
		Node.Offset = Entry.CookedSerialOffset;
		Node.Size = Entry.CookedSerialSize;
	}
	return Query.Select(Nodes, Available, Target);
}

bool ReadZen(const FQuery& Query, FPackageId Id, TFunctionRef<bool()> IsCancelled, FScriptData& Out)
{
	const FIoChunkId Chunk = CreateIoChunkId(Id.Value(), 0, EIoChunkType::ExportBundleData);
	auto Total = FIoDispatcher::Get().GetSizeForChunk(Chunk);
	TArray<uint8> Header;
	if (!Total.IsOk() || Total.ValueOrDie() < sizeof(FZenPackageSummary) ||
	    !ReadChunk(Chunk, 0, sizeof(FZenPackageSummary), IsCancelled, Header))
	{
		return false;
	}
	FZenPackageSummary Summary;
	FMemory::Memcpy(&Summary, Header.GetData(), sizeof(Summary));
	if (Summary.bHasVersioningInfo > 1 || !(Summary.PackageFlags & PKG_Cooked) ||
	    Summary.HeaderSize < sizeof(Summary) || Summary.HeaderSize > HeaderLimit ||
	    Summary.HeaderSize >= Total.ValueOrDie() || !ReadChunk(Chunk, 0, Summary.HeaderSize, IsCancelled, Header) ||
	    FMemory::Memcmp(&Summary, Header.GetData(), sizeof(Summary)) != 0)
	{
		return false;
	}
	FNode Target;
	return DecodeZen(Query, Header, Summary, Total.ValueOrDie() - Summary.HeaderSize, Out.Names, Target) &&
	       ReadChunk(Chunk, Summary.HeaderSize + Target.Offset, Target.Size, IsCancelled, Out.Bytes);
}

/// Split packages encode FName as a local index and a number.
class FHeaderReader final : public FMemoryReader
{
public:
	FHeaderReader(const TArray<uint8>& Header, TArray<FName>& InNames) : FMemoryReader(Header, true), Names(InNames)
	{
		SetFilterEditorOnly(true);
		ArMaxSerializeSize = HeaderLimit;
	}

	using FMemoryReader::operator<<;

	FArchive& operator<<(FName& Value) override
	{
		int32 Index = INDEX_NONE, Number = 0;
		*this << Index << Number;
		if (IsError() || !Names.IsValidIndex(Index) || Number < 0)
		{
			SetError();
		}
		else
		{
			Value = FName(Names[Index], Number);
		}
		return *this;
	}

	bool DecodeNames(const FPackageFileSummary& Summary)
	{
		SetUEVer(Summary.GetFileVersionUE());
		SetLicenseeUEVer(Summary.GetFileVersionLicenseeUE());
		SetCustomVersions(Summary.GetCustomVersionContainer());
		SetUseUnversionedPropertySerialization((Summary.GetPackageFlags() & PKG_UnversionedProperties) != 0);
		Seek(Summary.NameOffset);
		Names.Reserve(Summary.NameCount);
		for (int32 Index = 0; Index < Summary.NameCount; ++Index)
		{
			FNameEntrySerialized Entry(ENAME_LinkerConstructor);
			*this << Entry;
			if (IsError())
			{
				return false;
			}
			Names.Add(FName(Entry));
		}
		return true;
	}

private:
	TArray<FName>& Names;
};

EKind ImportKind(FPackageIndex ClassIndex, const TArray<FObjectImport>& Imports)
{
	if (!ClassIndex.IsImport() || !Imports.IsValidIndex(ClassIndex.ToImport()))
	{
		return EKind::Other;
	}
	const FObjectImport& Class = Imports[ClassIndex.ToImport()];
	if (Class.ClassName != NAME_Class || Class.ClassPackage != TEXT("/Script/CoreUObject") ||
	    !Class.OuterIndex.IsImport() || !Imports.IsValidIndex(Class.OuterIndex.ToImport()))
	{
		return EKind::Other;
	}
	const FObjectImport& Module = Imports[Class.OuterIndex.ToImport()];
	if (!Module.OuterIndex.IsNull() || Module.ObjectName != TEXT("/Script/Niagara") || Module.ClassName != NAME_Package)
	{
		return EKind::Other;
	}
	if (Class.ObjectName == TEXT("NiagaraScript"))
	{
		return EKind::Script;
	}
	if (Class.ObjectName == TEXT("NiagaraEmitter"))
	{
		return EKind::Emitter;
	}
	return Class.ObjectName == TEXT("NiagaraSystem") ? EKind::System : EKind::Other;
}

bool DecodePak(const FQuery& Query, const TArray<uint8>& Header, int64 Available, TArray<FName>& Names, FNode& Target)
{
	FHeaderReader Reader(Header, Names);
	FPackageFileSummary Summary;
	Reader << Summary;
	if (Reader.IsError() || Summary.Tag != PACKAGE_FILE_TAG || !(Summary.GetPackageFlags() & PKG_Cooked) ||
	    Summary.TotalHeaderSize != Header.Num() || Summary.GetFileVersionUE() != GPackageFileUEVersion ||
	    FName(*Summary.PackageName) != Query.Package || Summary.NameOffset < Reader.Tell() ||
	    Summary.NameOffset >= Header.Num() || Summary.ExportOffset < Reader.Tell() ||
	    Summary.ExportOffset >= Header.Num() || Summary.ImportOffset < Reader.Tell() ||
	    Summary.ImportOffset >= Header.Num() || Summary.NameCount <= 0 || Summary.NameCount > TableLimit ||
	    Summary.ImportCount <= 0 || Summary.ImportCount > TableLimit || Summary.ExportCount <= 0 ||
	    Summary.ExportCount > TableLimit || !Reader.DecodeNames(Summary))
	{
		return false;
	}
	TArray<FObjectImport> Imports;
	Imports.SetNum(Summary.ImportCount);
	Reader.Seek(Summary.ImportOffset);
	for (FObjectImport& Import : Imports)
	{
		Reader << Import;
		if (Reader.IsError())
		{
			return false;
		}
	}
	TArray<FNode> Nodes;
	Nodes.Reserve(Summary.ExportCount);
	Reader.Seek(Summary.ExportOffset);
	for (int32 Index = 0; Index < Summary.ExportCount; ++Index)
	{
		FObjectExport Export;
		Reader << Export;
		if (Reader.IsError() || Export.OuterIndex.IsImport() || Export.SerialSize < 0 ||
		    (Export.SerialSize && Export.SerialOffset < Summary.TotalHeaderSize))
		{
			return false;
		}
		FNode& Node = Nodes.AddDefaulted_GetRef();
		Node.Name = Export.ObjectName;
		Node.Parent = Export.OuterIndex.IsNull() ? INDEX_NONE : Export.OuterIndex.ToExport();
		Node.Kind = ImportKind(Export.ClassIndex, Imports);
		Node.Flags = Export.ObjectFlags;
		Node.Offset = Export.SerialSize ? uint64(Export.SerialOffset - Summary.TotalHeaderSize) : 0;
		Node.Size = uint64(Export.SerialSize);
	}
	return Query.Select(Nodes, Available, Target);
}

bool ReadPak(const FQuery& Query, TFunctionRef<bool()> IsCancelled, FScriptData& Out)
{
	IPlatformFile* Pak = FPlatformFileManager::Get().FindPlatformFile(TEXT("PakFile"));
	FString AssetPath;
	if (!Pak || IsCancelled() ||
	    !FPackageName::TryConvertLongPackageNameToFilename(Query.Package.ToString(), AssetPath, TEXT(".uasset")))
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
	if (HeaderSize <= 0 || HeaderSize > HeaderLimit || PayloadSize <= 0)
	{
		return false;
	}
	TArray<uint8> Header;
	Header.SetNumUninitialized(int32(HeaderSize));
	FNode Target;
	if (!HeaderFile->Read(Header.GetData(), Header.Num()) ||
	    !DecodePak(Query, Header, PayloadSize, Out.Names, Target) || IsCancelled() || !PayloadFile->Seek(Target.Offset))
	{
		return false;
	}
	Out.Bytes.SetNumUninitialized(int32(Target.Size));
	return PayloadFile->Read(Out.Bytes.GetData(), Out.Bytes.Num()) && !IsCancelled();
}
} // namespace ScriptPackages

bool ReadScriptData(FName PackageName, FName AssetName, const FString& Script, TFunctionRef<bool()> IsCancelled,
                    FScriptData& Out, FString& Error)
{
	using namespace ScriptPackages;
	const FString Name = PackageName.ToString();
	FQuery Query{PackageName, AssetName, {}};
	if (IsInGameThread() || AssetName.IsNone() || !FPackageName::IsValidLongPackageName(Name) ||
	    Name.StartsWith(TEXT("/Mod_")) || Name.StartsWith(TEXT("/Game/")) || IsCancelled() || Script.IsEmpty() ||
	    Script.Len() >= NAME_SIZE || Script.Contains(TEXT(":")) || Script.Contains(TEXT("/")) ||
	    Script.ParseIntoArray(Query.Parts, TEXT("."), false) > 16 || Query.Parts.IsEmpty() ||
	    Query.Parts.ContainsByPredicate([](const FString& Part) { return Part.IsEmpty(); }))
	{
		Error = TEXT("Invalid or cancelled host Niagara script request.");
		return false;
	}

	if (FIoDispatcher::IsInitialized())
	{
		const FPackageId Id = FPackageId::FromName(PackageName);
		FPackageStore& Store = FPackageStore::Get();
		bool bZen = false;
		{
			FPackageStoreReadScope Scope(Store);
			FPackageStoreEntry Entry;
			FName Source;
			FPackageId Destination;
			const auto Status = Store.GetPackageStoreEntry(Id, PackageName, Entry);
			if (Store.GetPackageRedirectInfo(Id, Source, Destination) ||
			    (Status != EPackageStoreEntryStatus::Missing && Status != EPackageStoreEntryStatus::Ok))
			{
				Error = TEXT("Unavailable or redirected Niagara package: ") + Name;
				return false;
			}
			bZen = Status == EPackageStoreEntryStatus::Ok;
		}
		if (bZen)
		{
			if (ReadZen(Query, Id, IsCancelled, Out))
			{
				return true;
			}
			Error = TEXT("Cannot resolve the native Niagara script in IoStore: ") + Name + TEXT(":") + Script;
			return false;
		}
	}
	if (!ReadPak(Query, IsCancelled, Out))
	{
		Error = TEXT("Cannot resolve the native Niagara script in Pak: ") + Name + TEXT(":") + Script;
		return false;
	}
	return true;
}
} // namespace ModContent::NiagaraMaps
