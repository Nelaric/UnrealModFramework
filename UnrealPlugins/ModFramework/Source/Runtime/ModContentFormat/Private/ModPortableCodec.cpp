// Copyright (c) 2026 Nelaric Contributors
/** @file ModPortableCodec.cpp
 * @brief Encodes and verifies paired uncooked source and portable object
 * streams.
 * @details Fixed-width little-endian fields, length-prefixed UTF-8 and
 * bounded table counts
 * make this wire format independent of native structure layouts, pointers
 * and FName indices.
 */
#include "ModPortableContent.h"

#include "ModContentValidation.h"
#include "ModSourceBindings.h"
#include "Containers/StringConv.h"
#include "IO/IoHash.h"
#include "UObject/ObjectMacros.h"
#include "UObject/ObjectVersion.h"
#include "UObject/PackageTrailer.h"

#include <type_traits>

THIRD_PARTY_INCLUDES_START
// OpenSSL's UI typedef conflicts with the CoreUObject namespace.
#pragma push_macro("UI")
#undef UI
#define UI UMFOpenSSLUI
#include <openssl/sha.h>
#pragma pop_macro("UI")
THIRD_PARTY_INCLUDES_END

namespace ModContent
{
namespace
{
constexpr uint32 SourceMagic = 0x30464d55;   // UMF0
constexpr uint32 PortableMagic = 0x31464d55; // UMF1
template <bool bWriting, typename T> using TWireValue = std::conditional_t<bWriting, const T, T>;

/** @brief Emits the same byte sequence into a section or a streaming package
 * identity. A large resource graph need not be duplicated just to determine
 * a cache key.
 */
class FContentSink
{
public:
	explicit FContentSink(TArray<uint8>& Bytes) : Output(&Bytes)
	{
	}

	explicit FContentSink(SHA256_CTX& InHash) : Hash(&InHash)
	{
	}

	int32 Num() const
	{
		return Size;
	}

	bool Append(const uint8* Data, int32 Count)
	{
		if (Output)
		{
			Output->Append(Data, Count);
		}
		else if (SHA256_Update(Hash, Data, static_cast<SIZE_T>(Count)) != 1)
		{
			return false;
		}
		Size += Count;
		return true;
	}

private:
	TArray<uint8>* Output = nullptr;
	SHA256_CTX* Hash = nullptr;
	int32 Size = 0;
};

/** @brief The same field walk serves both directions. The writing
 * specializations accept immutable source objects, while the reader fills a
 * private graph before validation.
 */
template <bool bWriting> class TContentStream
{
	using FStorage = std::conditional_t<bWriting, FContentSink, TConstArrayView<uint8>>;

public:
	explicit TContentStream(FStorage InBytes) : Storage(InBytes)
	{
	}

	int32 Remaining() const
	{
		return bWriting ? MaxSectionSize - Storage.Num() : Storage.Num() - Offset;
	}

	bool Complete() const
	{
		return bWriting || Remaining() == 0;
	}

	bool Header(uint32 Expected)
	{
		uint32 Magic = Expected;
		uint32 Version = ContentVersion;
		return Word(Magic) && Magic == Expected && Word(Version) && Version == ContentVersion;
	}

	bool Word(TWireValue<bWriting, uint32>& Value)
	{
		if (Remaining() < 4)
		{
			return false;
		}
		if constexpr (bWriting)
		{
			const uint8 Bytes[] = {static_cast<uint8>(Value), static_cast<uint8>(Value >> 8),
			                       static_cast<uint8>(Value >> 16), static_cast<uint8>(Value >> 24)};
			return Storage.Append(Bytes, 4);
		}
		else
		{
			const uint8* Bytes = Storage.GetData() + Offset;
			Value = uint32(Bytes[0]) | (uint32(Bytes[1]) << 8) | (uint32(Bytes[2]) << 16) | (uint32(Bytes[3]) << 24);
			Offset += 4;
			return true;
		}
	}

	bool Integer(TWireValue<bWriting, int32>& Value)
	{
		uint32 Bits = bWriting ? static_cast<uint32>(Value) : 0;
		if (!Word(Bits))
		{
			return false;
		}
		if constexpr (!bWriting)
		{
			Value = static_cast<int32>(Bits);
		}
		return true;
	}

	bool Byte(TWireValue<bWriting, uint8>& Value)
	{
		if (Remaining() < 1)
		{
			return false;
		}
		if constexpr (bWriting)
		{
			return Storage.Append(&Value, 1);
		}
		else
		{
			Value = Storage[Offset++];
			return true;
		}
	}

	// Keep L0 and package header bytes as views. An unchecked engine archive read could
	// attempt to allocate using attacker-controlled counts before detecting truncation.
	bool ReadView(int32 Count, TConstArrayView<uint8>& Bytes)
	{
		static_assert(!bWriting);
		if (Count < 0 || Count > Remaining())
		{
			return false;
		}
		Bytes = TConstArrayView<uint8>(Storage.GetData() + Offset, Count);
		Offset += Count;
		return true;
	}

	bool Span(TConstArrayView<uint8>& Bytes)
	{
		int32 Count = Bytes.Num();
		if (!Integer(Count) || Count < 0 || Count > Remaining())
		{
			return false;
		}
		if constexpr (!bWriting)
		{
			return ReadView(Count, Bytes);
		}
		else
		{
			return Count == 0 || Storage.Append(Bytes.GetData(), Count);
		}
	}

	bool Blob(TWireValue<bWriting, TArray<uint8>>& Bytes)
	{
		TConstArrayView<uint8> View(Bytes);
		if (!Span(View))
		{
			return false;
		}
		// Payload storage is bounded separately by the non-overlapping section spans.
		if constexpr (!bWriting)
		{
			if (!View.IsEmpty())
			{
				Bytes.Append(View.GetData(), View.Num());
			}
		}
		return true;
	}

	bool Text(TWireValue<bWriting, FString>& Value, int32 MaxBytes = Limits::MaxStringBytes)
	{
		if constexpr (bWriting)
		{
			if (Value.Len() > MaxBytes)
			{
				return false;
			}
			const FTCHARToUTF8 Encoded(*Value, Value.Len());
			if (Encoded.Length() > MaxBytes || !ReserveText(Encoded.Length()))
			{
				return false;
			}
			TConstArrayView<uint8> Bytes(reinterpret_cast<const uint8*>(Encoded.Get()), Encoded.Length());
			const FUTF8ToTCHAR RoundTrip(Encoded.Get(), Encoded.Length());
			return !Bytes.Contains(0) && RoundTrip.Length() == Value.Len() &&
			       FMemory::Memcmp(RoundTrip.Get(), *Value, Value.Len() * sizeof(TCHAR)) == 0 && Span(Bytes);
		}
		else
		{
			TConstArrayView<uint8> Bytes;
			if (!Span(Bytes) || Bytes.Num() > MaxBytes || !ReserveText(Bytes.Num()) || Bytes.Contains(0))
			{
				return false;
			}
			// UE conversion replaces invalid code points. Reject a lossy conversion before
			// it can alias two distinct names, paths or symbols.
			const FUTF8ToTCHAR Decoded(reinterpret_cast<const ANSICHAR*>(Bytes.GetData()), Bytes.Num());
			const FTCHARToUTF8 RoundTrip(Decoded.Get(), Decoded.Length());
			if (RoundTrip.Length() != Bytes.Num() ||
			    FMemory::Memcmp(RoundTrip.Get(), Bytes.GetData(), Bytes.Num()) != 0)
			{
				return false;
			}
			Value = FString(Decoded.Length(), Decoded.Get());
			return true;
		}
	}

	template <typename T>
	bool Table(T& Items, int32 Limit, int32 MinimumBytes, bool (*Visit)(TContentStream&, decltype(Items[0])))
	{
		int32 Count = Items.Num();
		if (!Integer(Count) || Count < 0 || Count > Limit || Count > Remaining() / MinimumBytes ||
		    !ReserveStorage(int64(Count) * int64(sizeof(Items[0]))))
		{
			return false;
		}
		if constexpr (!bWriting)
		{
			Items.SetNum(Count);
		}
		for (auto& Item : Items)
		{
			if (!Visit(*this, Item))
			{
				return false;
			}
		}
		return true;
	}

private:
	bool ReserveStorage(int64 Size)
	{
		if (Size > MetadataRemaining)
		{
			return false;
		}
		MetadataRemaining -= Size;
		return true;
	}

	bool ReserveText(int32 Utf8Length)
	{
		// Charge an upper bound per string including its terminator and allocator overhead.
		return ReserveStorage(int64(Utf8Length + 1) * int64(sizeof(TCHAR)) + 16);
	}

	FStorage Storage;
	int32 Offset = 0;
	int64 MetadataRemaining = Limits::MaxAllocation;
};

using FContentReader = TContentStream<false>;
using FContentWriter = TContentStream<true>;

template <bool bWriting> bool TransferString(TContentStream<bWriting>& Stream, TWireValue<bWriting, FString>& Value)
{
	return Stream.Text(Value);
}

template <bool bWriting> bool TransferIndex(TContentStream<bWriting>& Stream, TWireValue<bWriting, int32>& Index)
{
	return Stream.Integer(Index);
}

template <bool bWriting>
bool TransferVersion(TContentStream<bWriting>& Stream, TWireValue<bWriting, FPortableVersion>& Revision)
{
	return Stream.Word(Revision.Key.A) && Stream.Word(Revision.Key.B) && Stream.Word(Revision.Key.C) &&
	       Stream.Word(Revision.Key.D) && Stream.Integer(Revision.Version);
}

template <bool bWriting>
bool TransferImport(TContentStream<bWriting>& Stream, TWireValue<bWriting, FPortableImport>& Import)
{
	return Stream.Text(Import.ClassPackage) && Stream.Text(Import.ClassName) && Stream.Text(Import.ObjectName) &&
	       Stream.Integer(Import.Outer);
}

template <bool bWriting>
bool TransferRelocation(TContentStream<bWriting>& Stream, TWireValue<bWriting, FRelocation>& Fixup)
{
	uint8 Kind = static_cast<uint8>(Fixup.Kind);
	if (!Stream.Integer(Fixup.Offset) || !Stream.Byte(Kind) || Kind > static_cast<uint8>(ERelocation::Resource) ||
	    !Stream.Integer(Fixup.Index) || !Stream.Integer(Fixup.Number))
	{
		return false;
	}
	if constexpr (!bWriting)
	{
		Fixup.Kind = static_cast<ERelocation>(Kind);
	}
	return true;
}

template <bool bWriting>
bool TransferTag(TContentStream<bWriting>& Stream, TWireValue<bWriting, FPortableAssetTag>& Tag)
{
	return Stream.Text(Tag.Name) && Stream.Text(Tag.Value, Limits::MaxTagValueBytes);
}

template <bool bWriting>
bool TransferExport(TContentStream<bWriting>& Stream, TWireValue<bWriting, FPortableExport>& Export)
{
	uint8 IsAsset = Export.bIsAsset ? 1 : 0;
	if (!Stream.Text(Export.ObjectName) || !Stream.Integer(Export.Class) || !Stream.Integer(Export.Outer) ||
	    !Stream.Integer(Export.Super) || !Stream.Integer(Export.Template) || !Stream.Word(Export.ObjectFlags) ||
	    !Stream.Byte(IsAsset) || IsAsset > 1 || !Stream.Integer(Export.ScriptStart) ||
	    !Stream.Integer(Export.ScriptEnd))
	{
		return false;
	}
	if constexpr (!bWriting)
	{
		Export.bIsAsset = IsAsset != 0;
	}
	for (auto& Group : Export.Dependencies)
	{
		if (!Stream.Table(Group, Limits::MaxDependencies, 4, TransferIndex<bWriting>))
		{
			return false;
		}
	}
	return Stream.Blob(Export.Data) &&
	       Stream.Table(Export.Relocations, Limits::MaxRelocations, 13, TransferRelocation<bWriting>) &&
	       Stream.Table(Export.AssetTags, Limits::MaxAssetTags, 8, TransferTag<bWriting>);
}

template <bool bWriting>
bool TransferResource(TContentStream<bWriting>& Stream, TWireValue<bWriting, FResourceSlot>& Slot)
{
	// Resource kinds share the content protocol. Reject an unknown
	// version before reading any body or dependency list.
	uint32 Version = ContentVersion;
	return Stream.Text(Slot.Kind) && Stream.Word(Version) && Version == ContentVersion && Stream.Blob(Slot.Input) &&
	       Stream.Table(Slot.Dependencies, Limits::MaxDependencies, 4, TransferIndex<bWriting>);
}

template <bool bWriting>
bool TransferPackage(TContentStream<bWriting>& Stream, TWireValue<bWriting, FPortablePackage>& Package)
{
	return Stream.Text(Package.PackageName) && Stream.Word(Package.PackageFlags) &&
	       Stream.Table(Package.Names, Limits::MaxNames, 4, TransferString<bWriting>) &&
	       Stream.Table(Package.Imports, Limits::MaxImports, 16, TransferImport<bWriting>) &&
	       Stream.Table(Package.Exports, Limits::MaxExports, 61, TransferExport<bWriting>) &&
	       Stream.Table(Package.CustomVersions, Limits::MaxVersions, 20, TransferVersion<bWriting>) &&
	       Stream.Table(Package.SoftReferences, Limits::MaxSoftReferences, 4, TransferString<bWriting>) &&
	       Stream.Table(Package.Resources, Limits::MaxResources, 16, TransferResource<bWriting>) &&
	       Stream.Table(Package.SourcePackages, MaxSourceFiles, 4, TransferString<bWriting>);
}

template <bool bWriting>
bool TransferIdentity(TContentStream<bWriting>& Stream, TWireValue<bWriting, FPortableContent>& Content)
{
	return Stream.Header(PortableMagic) && Stream.Text(Content.PluginName) && Stream.Text(Content.ContractDigest) &&
	       Stream.Text(Content.SourceDigest) && Stream.Word(Content.Changelist);
}

template <bool bWriting>
bool TransferPackages(TContentStream<bWriting>& Stream, TWireValue<bWriting, FPortableContent>& Content)
{
	return Stream.Table(Content.Packages, Limits::MaxPackages, 36, TransferPackage<bWriting>) && Stream.Complete();
}

// Package headers are untrusted even when the outer archive digest is valid. Read only
// the bounded UE5 summary prefix needed to identify the original, migrated asset.
bool MatchSavedName(FContentReader& Reader, const FString& Expected)
{
	const auto Units = StringCast<UTF16CHAR>(*Expected, Expected.Len());
	int32 Count = 0;
	if (!Reader.Integer(Count) || (Count != Units.Length() + 1 && Count != -(Units.Length() + 1)))
	{
		return false;
	}
	const int32 Width = Count < 0 ? 2 : 1;
	TConstArrayView<uint8> Bytes;
	if (!Reader.ReadView((Units.Length() + 1) * Width, Bytes))
	{
		return false;
	}
	for (int32 Index = 0; Index <= Units.Length(); ++Index)
	{
		const int32 Start = Index * Width;
		const uint32 Unit = Bytes[Start] | (Width == 2 ? uint32(Bytes[Start + 1]) << 8 : 0u);
		if (Unit != (Index == Units.Length() ? 0u : static_cast<uint32>(Units.Get()[Index])))
		{
			return false;
		}
	}
	return true;
}

bool MatchSourcePackage(TConstArrayView<uint8> Bytes, const FString& Name, bool IsMap, int32& HeaderSize)
{
	FContentReader Reader(Bytes);
	uint32 Magic = 0, UE5 = 0, Flags = 0;
	int32 Legacy = 0, VersionCount = 0;
	TConstArrayView<uint8> Ignored;
	if (!Reader.Word(Magic) || Magic != PACKAGE_FILE_TAG || !Reader.Integer(Legacy) || (Legacy != -9 && Legacy != -8) ||
	    !Reader.ReadView(8, Ignored) || !Reader.Word(UE5) || !Reader.ReadView(4, Ignored) ||
	    UE5 < uint32(EUnrealEngineObjectUE5Version::INITIAL_VERSION) ||
	    UE5 > uint32(EUnrealEngineObjectUE5Version::AUTOMATIC_VERSION))
	{
		return false;
	}

	// The summary moved the header size ahead of custom versions when saved hashes arrived.
	const bool HasSavedHash = UE5 >= uint32(EUnrealEngineObjectUE5Version::PACKAGE_SAVED_HASH);
	if (HasSavedHash && (!Reader.ReadView(sizeof(FIoHash::ByteArray), Ignored) || !Reader.Integer(HeaderSize)))
	{
		return false;
	}
	constexpr int32 CustomVersionSize = 20; // Four GUID words and one revision.
	return Reader.Integer(VersionCount) && VersionCount >= 0 && VersionCount <= Limits::MaxVersions &&
	       Reader.ReadView(VersionCount * CustomVersionSize, Ignored) && (HasSavedHash || Reader.Integer(HeaderSize)) &&
	       MatchSavedName(Reader, Name) && Reader.Word(Flags) && HeaderSize >= Bytes.Num() - Reader.Remaining() &&
	       HeaderSize <= Bytes.Num() && (Flags & (PKG_Cooked | PKG_FilterEditorOnly)) == 0 &&
	       ((Flags & PKG_ContainsMap) != 0) == IsMap;
}

bool ReadUnsigned64(FContentReader& Reader, uint64& Value)
{
	uint32 Low = 0, High = 0;
	if (!Reader.Word(Low) || !Reader.Word(High))
	{
		return false;
	}
	Value = Low | (uint64(High) << 32);
	return true;
}

/** @brief Stores only path and payload identities while walking source bytes
 * in place.
 */
class FSourceInventory
{
public:
	bool Add(const FString& Path, TConstArrayView<uint8> Bytes, const FString& PluginName)
	{
		if (Bytes.IsEmpty() || !IsSafePath(Path) ||
		    (!Paths.IsEmpty() && Paths.Last().Compare(Path, ESearchCase::CaseSensitive) >= 0))
		{
			return false;
		}
		Paths.Add(Path);

		const bool IsMap = Path.EndsWith(TEXT(".umap"), ESearchCase::CaseSensitive);
		if (IsMap || Path.EndsWith(TEXT(".uasset"), ESearchCase::CaseSensitive))
		{
			const FString Name = TEXT("/") + PluginName + TEXT("/") + Path.LeftChop(IsMap ? 5 : 7);
			int32 HeaderSize = 0;
			return MatchSourcePackage(Bytes, Name, IsMap, HeaderSize) && CheckTrailer(Bytes, HeaderSize);
		}
		if (Path.StartsWith(TEXT("VirtualizedPayloads/"), ESearchCase::CaseSensitive))
		{
			const FIoHash Hash = FIoHash::HashBuffer(Bytes.GetData(), Bytes.Num());
			const FString Expected = TEXT("VirtualizedPayloads/") +
			                         BytesToHex(Hash.GetBytes(), sizeof(FIoHash::ByteArray)).ToLower() +
			                         TEXT(".upayload");
			if (!Path.Equals(Expected, ESearchCase::CaseSensitive))
			{
				return false;
			}
			Available.Add(Hash, Bytes.Num());
			return true;
		}
		return Path.EndsWith(TEXT(".ubulk"), ESearchCase::CaseSensitive) ||
		       Path.EndsWith(TEXT(".uptnl"), ESearchCase::CaseSensitive) ||
		       Path.EndsWith(TEXT(".upayload"), ESearchCase::CaseSensitive) ||
		       (Path.EndsWith(TEXT(".uexp"), ESearchCase::CaseSensitive) && CheckTrailer(Bytes, 0));
	}

	// Sorting keeps lookups bounded even for adversarial filenames and payload IDs
	// that deliberately collide in the engine's 32-bit hash tables.
	bool Finalize()
	{
		Paths.Sort();
		for (int32 Index = 1; Index < Paths.Num(); ++Index)
		{
			if (Paths[Index - 1] == Paths[Index])
			{
				return false;
			}
		}
		Required.Sort([](const auto& A, const auto& B) { return A.Key < B.Key; });
		int32 Unique = 0;
		for (const auto& Entry : Required)
		{
			if (Unique && Required[Unique - 1].Key == Entry.Key)
			{
				if (Required[Unique - 1].Value != Entry.Value)
				{
					return false;
				}
			}
			else
			{
				Required[Unique++] = Entry;
			}
		}
		Required.SetNum(Unique, EAllowShrinking::No);
		return Unique <= MaxSourceFiles;
	}

	void ExportRequired(TMap<FIoHash, uint64>& Out) const
	{
		Out.Reset();
		Out.Reserve(Required.Num());
		for (const auto& Entry : Required)
		{
			Out.Add(Entry.Key, Entry.Value);
		}
	}

	bool Matches(const FPortableContent& Content, FString& Error) const
	{
		if (Available.Num() != Required.Num())
		{
			Error = TEXT("Missing or unexpected detached payloads.");
			return false;
		}
		for (const auto& Pair : Required)
		{
			const uint64* Size = Available.Find(Pair.Key);
			if (!Size || *Size != Pair.Value)
			{
				Error = TEXT("Inconsistent detached payload size or identity.");
				return false;
			}
		}
		return ValidateSourceBindings(Paths, Content, Error);
	}

private:
	// UE workspace trailers contain either local compressed buffers or hashes into a
	// virtualization backend. References into the author's workspace cannot be replayed.
	bool CheckTrailer(TConstArrayView<uint8> Bytes, int32 HeaderSize)
	{
		using FFooter = UE::FPackageTrailer::FFooter;
		using FHeader = UE::FPackageTrailer::FHeader;
		constexpr int32 FooterSize = FFooter::SizeOnDisk;
		if (Bytes.Num() < FooterSize)
		{
			return true;
		}
		FContentReader Footer(Bytes.Right(FooterSize));
		uint64 Tag = 0, TrailerSize = 0;
		uint32 PackageTag = 0;
		if (!ReadUnsigned64(Footer, Tag) || Tag != FFooter::FooterTag)
		{
			return true;
		}
		if (!ReadUnsigned64(Footer, TrailerSize) || !Footer.Word(PackageTag) || PackageTag != PACKAGE_FILE_TAG ||
		    TrailerSize < FHeader::StaticHeaderSizeOnDisk + FooterSize ||
		    TrailerSize > uint64(Bytes.Num() - HeaderSize))
		{
			return false;
		}
		FContentReader Trailer(Bytes.Right(static_cast<int32>(TrailerSize)));
		uint32 Version = 0, TableSize = 0, Count = 0;
		uint64 PayloadSize = 0;
		// Version 2 has 20-byte hashes, three 64-bit lengths/offsets, four flag bytes and an access byte.
		if (!ReadUnsigned64(Trailer, Tag) || Tag != FHeader::HeaderTag || !Trailer.Word(Version) || Version != 2 ||
		    !Trailer.Word(TableSize) || !ReadUnsigned64(Trailer, PayloadSize) || !Trailer.Word(Count) ||
		    Count > EntriesRemaining || TableSize != FHeader::StaticHeaderSizeOnDisk + 49 * Count ||
		    TableSize > TrailerSize - FooterSize || PayloadSize != TrailerSize - FooterSize - TableSize)
		{
			return false;
		}
		EntriesRemaining -= Count;
		uint64 LocalSize = 0;
		for (uint32 Index = 0; Index < Count; ++Index)
		{
			if (!CheckPayload(Trailer, LocalSize, PayloadSize))
			{
				return false;
			}
		}
		return LocalSize == PayloadSize;
	}

	bool CheckPayload(FContentReader& Trailer, uint64& LocalSize, uint64 PayloadSize)
	{
		TConstArrayView<uint8> Key;
		uint64 Offset = 0, StoredSize = 0, RawSize = 0;
		uint32 Flags = 0;
		uint8 Mode = 0;
		if (!Trailer.ReadView(sizeof(FIoHash::ByteArray), Key) || !ReadUnsigned64(Trailer, Offset) ||
		    !ReadUnsigned64(Trailer, StoredSize) || !ReadUnsigned64(Trailer, RawSize) || !Trailer.Word(Flags) ||
		    !Trailer.Byte(Mode))
		{
			return false;
		}
		const FIoHash Hash = FIoHash::FromView(FMemoryView(Key.GetData(), Key.Num()));
		if (Hash.IsZero())
		{
			return false;
		}
		if (Mode == uint8(UE::EPayloadAccessMode::Local))
		{
			if (Offset != LocalSize || StoredSize > PayloadSize - LocalSize)
			{
				return false;
			}
			LocalSize += StoredSize;
			return true;
		}
		if (Mode != uint8(UE::EPayloadAccessMode::Virtualized) || RawSize > MaxSectionSize || Offset != MAX_uint64)
		{
			return false;
		}
		Required.Emplace(Hash, RawSize);
		return true;
	}

	TArray<FString> Paths;
	TArray<TPair<FIoHash, uint64>> Required;
	TMap<FIoHash, uint64> Available;
	uint32 EntriesRemaining = Limits::MaxResources;
};

template <bool bWriting>
bool TransferSources(TContentStream<bWriting>& Stream, TConstArrayView<FSourceFile> Files, const FString& PluginName,
                     FSourceInventory& Inventory, FString& Error)
{
	int32 Count = Files.Num();
	if (!Stream.Header(SourceMagic) || !Stream.Integer(Count) || Count <= 0 || Count > MaxSourceFiles ||
	    Count > Stream.Remaining() / 8 || PluginName.Len() > Limits::MaxStringBytes)
	{
		Error = TEXT("Invalid source section header, file count or identity.");
		return false;
	}
	for (int32 Index = 0; Index < Count; ++Index)
	{
		FString Path;
		TConstArrayView<uint8> Bytes;
		if constexpr (bWriting)
		{
			Path = Files[Index].Path;
			Bytes = Files[Index].Data;
		}
		if (!Stream.Text(Path) || !Stream.Span(Bytes))
		{
			Error = TEXT("Malformed source file path or payload length.");
			return false;
		}
		if (!Inventory.Add(Path, Bytes, PluginName))
		{
			Error = TEXT("Invalid, duplicate, out-of-order or incompatible source file: ") + Path;
			return false;
		}
	}
	if (!Stream.Complete() || !Inventory.Finalize())
	{
		Error = TEXT("Unexpected source bytes, aliased paths or conflicting virtualized payloads.");
		return false;
	}
	return true;
}
} // namespace

FString PortablePackageDigest(const FPortablePackage& Package)
{
	SHA256_CTX Context;
	uint8 Hash[SHA256_DIGEST_LENGTH];
	FContentWriter Stream{FContentSink(Context)};
	if (SHA256_Init(&Context) != 1 || !TransferPackage(Stream, Package) || SHA256_Final(Hash, &Context) != 1)
	{
		return {};
	}
	return BytesToHex(Hash, sizeof(Hash)).ToLower();
}

bool CollectVirtualPayloads(TConstArrayView<FSourceFile> Files, const FString& PluginName,
                            TMap<FIoHash, uint64>& Required, FString& Error)
{
	if (Files.IsEmpty() || Files.Num() > MaxSourceFiles || PluginName.Len() > Limits::MaxStringBytes)
	{
		Error = TEXT("Invalid source inventory size or plugin identity.");
		return false;
	}
	FSourceInventory Inventory;
	for (const FSourceFile& File : Files)
	{
		if (!Inventory.Add(File.Path, File.Data, PluginName))
		{
			Error = TEXT("Cannot resolve payloads for migrated source file ") + File.Path;
			return false;
		}
	}
	if (!Inventory.Finalize())
	{
		Error = TEXT("Aliased source paths or conflicting virtualized payloads.");
		return false;
	}
	Inventory.ExportRequired(Required);
	return true;
}

bool EncodeContent(TConstArrayView<FSourceFile> Files, FPortableContent& Content, FPortablePayload& Out, FString& Error)
{
	FPortablePayload Encoded;
	FSourceInventory Inventory;
	FContentWriter Source{FContentSink(Encoded.Source)};
	// The author tool may append payloads after discovery. Recheck the final inventory
	// here because only these exact bytes participate in the published identity.
	if (!TransferSources(Source, Files, Content.PluginName, Inventory, Error))
	{
		return false;
	}
	Encoded.ContractDigest = Content.ContractDigest;
	FString PreviousDigest = Digest(Encoded.Source);
	Swap(PreviousDigest, Content.SourceDigest);
	FContentWriter Graph{FContentSink(Encoded.Portable)};
	if (!TransferIdentity(Graph, Content) || !TransferPackages(Graph, Content))
	{
		Error = TEXT("The portable graph exceeds a wire limit or contains a malformed value.");
	}
	else if (ValidateGraph(Content, Error) && Inventory.Matches(Content, Error))
	{
		Out = MoveTemp(Encoded);
		return true;
	}
	Swap(PreviousDigest, Content.SourceDigest);
	return false;
}

bool DecodeContent(const FPortablePayload& Payload, const FString& PluginName, FPortableContent& Out, FString& Error)
{
	if (Payload.Source.Num() > MaxSectionSize || Payload.Portable.Num() > MaxSectionSize)
	{
		Error = TEXT("Content section exceeds the size limit.");
		return false;
	}
	FPortableContent Decoded;
	FContentReader Graph(Payload.Portable);
	if (!TransferIdentity(Graph, Decoded) || !Decoded.PluginName.Equals(PluginName, ESearchCase::CaseSensitive) ||
	    !Decoded.ContractDigest.Equals(Payload.ContractDigest, ESearchCase::CaseSensitive) ||
	    !Decoded.SourceDigest.Equals(Digest(Payload.Source), ESearchCase::CaseSensitive))
	{
		Error = TEXT("The portable graph does not match this Mod, host contract or source inventory.");
		return false;
	}
	FSourceInventory Inventory;
	FContentReader Source(Payload.Source);
	if (!TransferSources(Source, {}, PluginName, Inventory, Error))
	{
		return false;
	}
	if (!TransferPackages(Graph, Decoded))
	{
		Error = TEXT("Invalid portable table length, encoding or section boundary.");
		return false;
	}
	if (!ValidateGraph(Decoded, Error) || !Inventory.Matches(Decoded, Error))
	{
		return false;
	}
	Out = MoveTemp(Decoded);
	return true;
}
} // namespace ModContent
