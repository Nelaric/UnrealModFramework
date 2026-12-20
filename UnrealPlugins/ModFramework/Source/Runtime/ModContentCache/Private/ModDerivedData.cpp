// Copyright (c) 2026 Nelaric Contributors
/** @file ModDerivedData.cpp
 * @brief Authenticated byte records and immutable container generations.
 * @details Only the computed identity of an admitted archive selects an
 * artifact. No path, count, allocation size or file extension comes from an
 * unauthenticated record.
 */
#include "ModDerivedData.h"

#include "ModCacheStorage.h"
#include "ModCacheTrust.h"
#include "ModPortableContent.h"

#include "Containers/StringConv.h"
#include "HAL/CriticalSection.h"
#include "HAL/PlatformProcess.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "Serialization/Archive.h"

THIRD_PARTY_INCLUDES_START
#include <openssl/sha.h>
THIRD_PARTY_INCLUDES_END

namespace ModContent
{
namespace
{
constexpr int32 KeyChars = 64;
constexpr int32 GenerationChars = 32;
constexpr int32 DescriptorSize = sizeof(uint64) + SHA256_DIGEST_LENGTH;
constexpr int32 BlockSize = 1024 * 1024;
constexpr int64 MaxArtifactBytes = 64ll * 1024 * 1024 * 1024;
constexpr TCHAR ManifestName[] = TEXT("ArtifactManifest");

/// Domains separate record types even when their input digests match.
enum class ERecord : uint8
{
	Resource = 1,
	Package = 2,
	Manifest = 3,
	Locator = 4
};

bool IsKey(const FString& Key)
{
	if (Key.Len() != KeyChars)
	{
		return false;
	}
	for (const TCHAR Ch : Key)
	{
		if (!(Ch >= '0' && Ch <= '9') && !(Ch >= 'a' && Ch <= 'f'))
		{
			return false;
		}
	}
	return true;
}

bool UpdateLength(SHA256_CTX& Hash, uint32 Size)
{
	const uint8 Bytes[] = {static_cast<uint8>(Size), static_cast<uint8>(Size >> 8), static_cast<uint8>(Size >> 16),
	                       static_cast<uint8>(Size >> 24)};
	return SHA256_Update(&Hash, Bytes, sizeof(Bytes)) == 1;
}

void AppendAscii(TArray<uint8>& Record, const FString& Text)
{
	for (const TCHAR Ch : Text)
	{
		Record.Add(static_cast<uint8>(Ch));
	}
}

TArray<uint8> Prefix(ERecord Kind, const FString& Key)
{
	TArray<uint8> Record{1, static_cast<uint8>(Kind)};
	AppendAscii(Record, Key);
	return Record;
}

void AppendDescriptor(TArray<uint8>& Record, uint64 Size, const uint8 (&Hash)[SHA256_DIGEST_LENGTH])
{
	for (int32 Shift = 0; Shift < 64; Shift += 8)
	{
		Record.Add(static_cast<uint8>(Size >> Shift));
	}
	Record.Append(Hash, SHA256_DIGEST_LENGTH);
}

bool MatchesSize(TConstArrayView<uint8> Descriptor, int64 Size)
{
	for (int32 I = 0; I < 8; ++I)
	{
		if (Descriptor[I] != static_cast<uint8>(static_cast<uint64>(Size) >> (I * 8)))
		{
			return false;
		}
	}
	return true;
}

bool MatchesHash(TConstArrayView<uint8> Descriptor, const uint8 (&Hash)[SHA256_DIGEST_LENGTH])
{
	return FMemory::Memcmp(Descriptor.GetData() + sizeof(uint64), Hash, SHA256_DIGEST_LENGTH) == 0;
}

// Prefix and all lengths are known from the caller's identity and backend. In the byte caches
// the payload follows the signed header and is checked separately before being returned.
bool ReadHeader(IFileHandle& File, TConstArrayView<uint8> Expected, int32 MetadataSize, TArray<uint8>& Metadata)
{
	TArray<uint8> Record;
	Record.SetNumUninitialized(Expected.Num() + MetadataSize + CacheTrust::TagSize);
	if (!File.Read(Record.GetData(), Record.Num()) ||
	    FMemory::Memcmp(Record.GetData(), Expected.GetData(), Expected.Num()) != 0 || !CacheTrust::Verify(Record))
	{
		return false;
	}
	Metadata.Append(Record.GetData() + Expected.Num(), MetadataSize);
	return true;
}

bool ReadRecord(const FString& Path, TConstArrayView<uint8> Expected, int32 MetadataSize, TArray<uint8>& Metadata)
{
	TUniquePtr<IFileHandle> File = CacheStorage::OpenFile(Path);
	return File && File->Size() == Expected.Num() + MetadataSize + CacheTrust::TagSize &&
	       ReadHeader(*File, Expected, MetadataSize, Metadata);
}

bool ByteEntry(ECacheLayer Layer, const FString& Key, bool bCreate, FString& Path, TArray<uint8>& Header)
{
	if (!IsKey(Key) || (Layer != ECacheLayer::Resource && Layer != ECacheLayer::Package))
	{
		return false;
	}
	const bool bResource = Layer == ECacheLayer::Resource;
	const FString Directory = CacheStorage::Directory(bResource ? TEXT("Resources") : TEXT("Packages"), bCreate);
	if (Directory.IsEmpty())
	{
		return false;
	}
	Path = Directory / Key;
	Header = Prefix(bResource ? ERecord::Resource : ERecord::Package, Key);
	return true;
}
} // namespace

FString CacheKey(TConstArrayView<FString> Fields)
{
	SHA256_CTX Hash;
	if (Fields.IsEmpty() || SHA256_Init(&Hash) != 1 || !UpdateLength(Hash, Fields.Num()))
	{
		return {};
	}
	for (const FString& Field : Fields)
	{
		if (Field.Len() > BlockSize)
		{
			return {};
		}
		const FTCHARToUTF8 Text(*Field, Field.Len());
		const FUTF8ToTCHAR RoundTrip(Text.Get(), Text.Length());
		if (RoundTrip.Length() != Field.Len() ||
		    (Field.Len() && FMemory::Memcmp(RoundTrip.Get(), *Field, Field.Len() * sizeof(TCHAR)) != 0) ||
		    !UpdateLength(Hash, Text.Length()) || SHA256_Update(&Hash, Text.Get(), Text.Length()) != 1)
		{
			return {};
		}
	}
	uint8 HashBytes[SHA256_DIGEST_LENGTH];
	return SHA256_Final(HashBytes, &Hash) == 1 ? BytesToHex(HashBytes, sizeof(HashBytes)).ToLower() : FString();
}

bool ReadDerivedData(ECacheLayer Layer, const FString& Key, TArray<uint8>& Out)
{
	FString Path;
	TArray<uint8> Expected, Descriptor;
	if (!ByteEntry(Layer, Key, false, Path, Expected))
	{
		return false;
	}
	TUniquePtr<IFileHandle> File = CacheStorage::OpenFile(Path);
	const int64 HeaderSize = Expected.Num() + DescriptorSize + CacheTrust::TagSize;
	const int64 FileSize = File ? File->Size() : 0;
	if (FileSize < HeaderSize || FileSize > HeaderSize + MaxSectionSize ||
	    !ReadHeader(*File, Expected, DescriptorSize, Descriptor))
	{
		return false;
	}
	const int64 Size = FileSize - HeaderSize;
	if (!MatchesSize(Descriptor, Size))
	{
		return false;
	}
	TArray<uint8> Bytes;
	Bytes.SetNumUninitialized(static_cast<int32>(Size));
	uint8 Hash[SHA256_DIGEST_LENGTH];
	if ((Size && !File->Read(Bytes.GetData(), Size)) || !SHA256(Bytes.GetData(), Bytes.Num(), Hash) ||
	    !MatchesHash(Descriptor, Hash))
	{
		return false;
	}
	Out = MoveTemp(Bytes);
	return true;
}

bool WriteDerivedData(ECacheLayer Layer, const FString& Key, TConstArrayView<uint8> Bytes)
{
	FString Path;
	TArray<uint8> Record;
	uint8 Hash[SHA256_DIGEST_LENGTH];
	if (Bytes.Num() > MaxSectionSize || !ByteEntry(Layer, Key, true, Path, Record) ||
	    !SHA256(Bytes.GetData(), Bytes.Num(), Hash))
	{
		return false;
	}
	AppendDescriptor(Record, Bytes.Num(), Hash);
	return CacheTrust::Seal(Record) && CacheStorage::PublishRecord(Path, Record, Bytes);
}

namespace
{
bool Cancelled(const FArtifactKey& Key)
{
	return Key.IsCancelled && Key.IsCancelled();
}

FString ArtifactIdentity(const FArtifactKey& Key)
{
	if (!IsKey(Key.ArchiveSha256) || !IsKey(Key.ContractDigest) || !IsKey(Key.TargetKey) || !IsKey(Key.PackageKey) ||
	    Key.BuilderVersion.IsEmpty())
	{
		return {};
	}
	return CacheKey({TEXT("UMF.Artifact.1"), Key.ArchiveSha256, Key.ContractDigest, Key.TargetKey, Key.PackageKey,
	                 Key.BuilderVersion, Key.bIoStore ? TEXT("IoStore") : TEXT("Pak")});
}

/** @brief Hashes outgoing streams directly from the trusted writer.
 * @details Never sign bytes read from the untrusted staging directory.
 */
class FArtifactStream final : public FArchive
{
public:
	FArtifactStream(const FArtifactKey& InKey, const FString& Path)
	    : Key(InKey), File(CacheStorage::CreateFileHandle(Path))
	{
		SetIsSaving(true);
		SetIsPersistent(true);
		if (!File || SHA256_Init(&Hash) != 1)
		{
			SetError();
		}
	}

	virtual int64 Tell() override
	{
		return Position;
	}

	virtual int64 TotalSize() override
	{
		return Position;
	}

	virtual void Seek(int64 Offset) override
	{
		if (Offset != Position)
		{
			SetError();
		}
	}

	virtual void Serialize(void* Buffer, int64 Size) override
	{
		if (IsError() || !File || Size < 0 || Size > MaxArtifactBytes - Position || (!Buffer && Size))
		{
			SetError();
			return;
		}
		const uint8* Bytes = static_cast<const uint8*>(Buffer);
		while (Size > 0)
		{
			const int64 Count = FMath::Min<int64>(Size, BlockSize);
			if (Cancelled(Key) || SHA256_Update(&Hash, Bytes, Count) != 1 || !File->Write(Bytes, Count))
			{
				SetError();
				return;
			}
			Bytes += Count;
			Position += Count;
			Size -= Count;
		}
	}

	bool Finish(TArray<uint8>& Manifest)
	{
		uint8 Bytes[SHA256_DIGEST_LENGTH];
		if (IsError() || Position <= 0 || !File || !File->Flush(true) || SHA256_Final(Bytes, &Hash) != 1)
		{
			return false;
		}
		File.Reset();
		AppendDescriptor(Manifest, Position, Bytes);
		return true;
	}

private:
	const FArtifactKey& Key;
	TUniquePtr<IFileHandle> File;
	SHA256_CTX Hash{};
	int64 Position = 0;
};

bool CheckFile(const FArtifactKey& Key, const FString& Path, TConstArrayView<uint8> Descriptor, int64& Remaining,
               TArray<uint8>& Buffer)
{
	TUniquePtr<IFileHandle> File = CacheStorage::OpenFile(Path);
	const int64 Size = File ? File->Size() : 0;
	SHA256_CTX Hash;
	if (Size <= 0 || Size > Remaining || !MatchesSize(Descriptor, Size) || SHA256_Init(&Hash) != 1)
	{
		return false;
	}
	Remaining -= Size;
	for (int64 Left = Size; Left > 0;)
	{
		const int64 Count = FMath::Min<int64>(Left, Buffer.Num());
		if (Cancelled(Key) || !File->Read(Buffer.GetData(), Count) ||
		    SHA256_Update(&Hash, Buffer.GetData(), Count) != 1)
		{
			return false;
		}
		Left -= Count;
	}
	uint8 Bytes[SHA256_DIGEST_LENGTH];
	return SHA256_Final(Bytes, &Hash) == 1 && MatchesHash(Descriptor, Bytes);
}

/// Advances the locator without overwriting a mounted generation.
class FArtifact
{
public:
	FArtifact(const FArtifactKey& InKey, FString InId, FString InRoot)
	    : Key(InKey), Id(MoveTemp(InId)), Root(MoveTemp(InRoot)), Locator(Root / (Id + TEXT(".entry")))
	{
		Files.Add(TEXT("Content.pak"));
		if (Key.bIoStore)
		{
			Files.Add(TEXT("Content.utoc"));
			Files.Add(TEXT("Content.ucas"));
		}
		Files.Add(ManifestName);
	}

	bool Find(FString& OutRoot) const
	{
		TArray<uint8> Bytes;
		if (!ReadRecord(Locator, Prefix(ERecord::Locator, Id), GenerationChars, Bytes))
		{
			return false;
		}
		FString Generation;
		for (const uint8 Ch : Bytes)
		{
			if (!(Ch >= '0' && Ch <= '9') && !(Ch >= 'a' && Ch <= 'f'))
			{
				return false;
			}
			Generation.AppendChar(static_cast<TCHAR>(Ch));
		}
		if (!CheckGeneration(Generation))
		{
			return false;
		}
		OutRoot = Root / Generation;
		return true;
	}

	bool Create(TFunctionRef<bool(FArchive&, FArchive*, FArchive*, FString&)> Build, FString& OutRoot,
	            FString& Error) const
	{
		const FString Generation = FGuid::NewGuid().ToString(EGuidFormats::DigitsLower);
		const FString Stage = CacheStorage::CreateStage(Generation);
		if (Stage.IsEmpty())
		{
			Error = TEXT("Could not reserve a private Mod artifact directory.");
			return false;
		}
		FString Uncommitted = Stage;
		ON_SCOPE_EXIT
		{
			if (!Uncommitted.IsEmpty())
			{
				CacheStorage::DiscardGeneration(Uncommitted, Files);
			}
		};
		if (!WriteStage(Stage, Generation, Build, Error))
		{
			return false;
		}
		const FString Destination = Root / Generation;
		if (Cancelled(Key) || !CacheStorage::PublishStage(Stage, Destination))
		{
			Error = TEXT("The completed Mod generation could not be moved into the cache.");
			return false;
		}
		Uncommitted = Destination;
		if (!CheckGeneration(Generation))
		{
			Error = TEXT("The completed Mod generation could not be verified.");
			return false;
		}

		// A competing process may commit a different, equally valid generation. Only the
		// small locator is replaced. No caller can observe partially produced containers.
		TArray<uint8> Record = Prefix(ERecord::Locator, Id);
		AppendAscii(Record, Generation);
		if (!CacheTrust::Seal(Record) || !CacheStorage::PublishRecord(Locator, Record))
		{
			Error = TEXT("Could not commit the Mod artifact index.");
			return false;
		}
		Uncommitted.Reset();
		OutRoot = Destination;
		return true;
	}

private:
	TArray<uint8> ManifestPrefix(const FString& Generation) const
	{
		TArray<uint8> Header = Prefix(ERecord::Manifest, Id);
		AppendAscii(Header, Generation);
		return Header;
	}

	bool CheckGeneration(const FString& Generation) const
	{
		const FString Directory = Root / Generation;
		const int32 Count = Files.Num() - 1;
		TArray<uint8> Entries;
		if (!CacheStorage::CheckInventory(Directory, Files) ||
		    !ReadRecord(Directory / ManifestName, ManifestPrefix(Generation), Count * DescriptorSize, Entries))
		{
			return false;
		}
		int64 Remaining = MaxArtifactBytes;
		TArray<uint8> Buffer;
		Buffer.SetNumUninitialized(BlockSize);
		for (int32 I = 0; I < Count; ++I)
		{
			const TConstArrayView<uint8> Descriptor(Entries.GetData() + I * DescriptorSize, DescriptorSize);
			if (!CheckFile(Key, Directory / Files[I], Descriptor, Remaining, Buffer))
			{
				return false;
			}
		}
		return !Cancelled(Key);
	}

	bool WriteStage(const FString& Stage, const FString& Generation,
	                TFunctionRef<bool(FArchive&, FArchive*, FArchive*, FString&)> Build, FString& Error) const
	{
		TArray<TUniquePtr<FArtifactStream>> Streams;
		for (int32 I = 0; I < Files.Num() - 1; ++I)
		{
			auto Stream = MakeUnique<FArtifactStream>(Key, Stage / Files[I]);
			if (Stream->IsError())
			{
				Error = TEXT("Could not open the native Mod staging files.");
				return false;
			}
			Streams.Add(MoveTemp(Stream));
		}
		if (!Build(*Streams[0], Key.bIoStore ? Streams[1].Get() : nullptr, Key.bIoStore ? Streams[2].Get() : nullptr,
		           Error))
		{
			if (Error.IsEmpty())
			{
				Error = TEXT("The Mod container writer failed.");
			}
			return false;
		}

		TArray<uint8> Manifest = ManifestPrefix(Generation);
		int64 Remaining = MaxArtifactBytes;
		for (const auto& Stream : Streams)
		{
			if (Cancelled(Key) || Stream->Tell() > Remaining || !Stream->Finish(Manifest))
			{
				Error = TEXT("The native Mod output is incomplete, oversized or cancelled.");
				return false;
			}
			Remaining -= Stream->Tell();
		}
		if (!CacheTrust::Seal(Manifest) || !CacheStorage::PublishRecord(Stage / ManifestName, Manifest))
		{
			Error = TEXT("Could not write the authenticated Mod artifact manifest.");
			return false;
		}
		return true;
	}

	const FArtifactKey& Key;
	const FString Id;
	const FString Root;
	const FString Locator;
	TArray<FString> Files;
};
} // namespace

bool PrepareArtifact(const FArtifactKey& Key, TFunctionRef<bool(FArchive&, FArchive*, FArchive*, FString&)> Build,
                     FString& OutRoot, FString& Error)
{
	const FString Id = ArtifactIdentity(Key);
	if (Id.IsEmpty() || Cancelled(Key))
	{
		Error = TEXT("Invalid or cancelled Mod artifact request.");
		return false;
	}

	// Coalesce duplicate builds in this process. Bounded lock striping keeps untrusted key
	// counts from growing a permanent table. Other processes publish independent generations.
	static FCriticalSection Locks[64];
	FCriticalSection& Gate = Locks[GetTypeHash(Id) % UE_ARRAY_COUNT(Locks)];
	while (!Gate.TryLock())
	{
		if (Cancelled(Key))
		{
			Error = TEXT("Cancelled while waiting for another Mod build.");
			return false;
		}
		FPlatformProcess::SleepNoStats(0.01f);
	}
	ON_SCOPE_EXIT
	{
		Gate.Unlock();
	};
	const FString Root = CacheStorage::Directory(TEXT("Artifacts"), true);
	if (Root.IsEmpty())
	{
		Error = TEXT("The native Mod artifact directory is unavailable.");
		return false;
	}
	const FArtifact Artifact(Key, Id, Root);
	if (Artifact.Find(OutRoot))
	{
		return true;
	}
	if (Cancelled(Key))
	{
		Error = TEXT("Mod artifact preparation was cancelled.");
		return false;
	}
	return Artifact.Create(Build, OutRoot, Error);
}
} // namespace ModContent
