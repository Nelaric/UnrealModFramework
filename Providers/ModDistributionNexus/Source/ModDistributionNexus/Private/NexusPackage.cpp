// Copyright (c) 2026 Nelaric Contributors
/** @file NexusPackage.cpp
 * @brief Streaming ZIP transport for a single UMF package on desktop and mobile.
 * @details The ZIP CRC is part of the container format. Identity and installation remain with ModRuntime.
 */
#include "NexusPackage.h"

#include "HAL/FileManager.h"
#include "Templates/UniquePtr.h"

THIRD_PARTY_INCLUDES_START
#include "zlib.h"
THIRD_PARTY_INCLUDES_END

namespace Mod::Distribution::Nexus
{
namespace
{
constexpr int64 PackageLimit = 64LL * 1024 * 1024 * 1024;
constexpr uint8 Magic[] = {'U', 'M', 'F', 'M', 'O', 'D', 0, 0};
constexpr uint32 LocalHeader = 0x04034b50;
constexpr uint32 CentralHeader = 0x02014b50;
constexpr uint32 EndRecord = 0x06054b50;
constexpr uint32 Zip64End = 0x06064b50;
constexpr uint32 Zip64Locator = 0x07064b50;
constexpr uint32 Descriptor = 0x08074b50;
constexpr uint16 HasDescriptor = 8;

// ZIP records are little-endian and can start at unaligned offsets.
void Put16(TArray<uint8>& Bytes, uint16 Value)
{
	Bytes.Add(static_cast<uint8>(Value));
	Bytes.Add(static_cast<uint8>(Value >> 8));
}

void Put32(TArray<uint8>& Bytes, uint32 Value)
{
	Put16(Bytes, static_cast<uint16>(Value));
	Put16(Bytes, static_cast<uint16>(Value >> 16));
}

void Put64(TArray<uint8>& Bytes, uint64 Value)
{
	Put32(Bytes, static_cast<uint32>(Value));
	Put32(Bytes, static_cast<uint32>(Value >> 32));
}

uint16 Read16(const uint8* Ptr)
{
	return uint16(Ptr[0]) | (uint16(Ptr[1]) << 8);
}

uint32 Read32(const uint8* Ptr)
{
	return uint32(Read16(Ptr)) | (uint32(Read16(Ptr + 2)) << 16);
}

uint64 Read64(const uint8* Ptr)
{
	return uint64(Read32(Ptr)) | (uint64(Read32(Ptr + 4)) << 32);
}

/** @brief Produces a stored ZIP member with a data descriptor, so uploading requires one pass and no scratch files. */
class FZipSource final : public FPackageSource
{
public:
	explicit FZipSource(TUniquePtr<FArchive> InFile)
	    : File(MoveTemp(InFile))
	    , Length(File->TotalSize())
	    , bLarge(Length >= int64(MAX_uint32) - 256)
	{
		MakeHeader(Head, false);
		MakeTrailer();
	}

	int64 Size() const override
	{
		return Head.Num() + Length + Tail.Num();
	}

	bool ReadPart(int32 Limit, TArray<uint8>& Out) override
	{
		const int32 Count = static_cast<int32>(FMath::Min<int64>(Limit, Size() - Position));
		Out.Reset(Count);
		if (Position < Head.Num())
		{
			const int32 Copy = FMath::Min(Count, Head.Num() - static_cast<int32>(Position));
			Out.Append(Head.GetData() + Position, Copy);
			Position += Copy;
		}
		const int64 PayloadEnd = Head.Num() + Length;
		if (Position < PayloadEnd && Out.Num() < Count)
		{
			const int32 Copy = static_cast<int32>(FMath::Min<int64>(Count - Out.Num(), PayloadEnd - Position));
			const int32 Start = Out.AddUninitialized(Copy);
			File->Serialize(Out.GetData() + Start, Copy);
			if (File->IsError())
			{
				return false;
			}
			Crc = static_cast<uint32>(crc32(Crc, Out.GetData() + Start, Copy));
			Position += Copy;
			if (Position == PayloadEnd)
			{
				// Rebuild the fixed-size footer now that the ZIP CRC is known.
				MakeTrailer();
			}
		}
		if (Out.Num() < Count)
		{
			const int32 Copy = Count - Out.Num();
			Out.Append(Tail.GetData() + (Position - PayloadEnd), Copy);
			Position += Copy;
		}
		return true;
	}

private:
	void MakeHeader(TArray<uint8>& Bytes, bool bDirectory) const
	{
		static constexpr ANSICHAR Name[] = "Package.mod";
		const uint16 Version = bLarge ? 45 : 20;
		const uint32 StoredSize = bLarge ? MAX_uint32 : (bDirectory ? static_cast<uint32>(Length) : 0);
		Put32(Bytes, bDirectory ? CentralHeader : LocalHeader);
		if (bDirectory)
		{
			Put16(Bytes, Version);
		}
		Put16(Bytes, Version);
		Put16(Bytes, HasDescriptor);
		Put16(Bytes, 0); // Stored
		Put16(Bytes, 0);
		Put16(Bytes, 0x21); // DOS epoch, 1980-01-01
		Put32(Bytes, bDirectory ? Crc : 0);
		Put32(Bytes, StoredSize);
		Put32(Bytes, StoredSize);
		Put16(Bytes, sizeof(Name) - 1);
		Put16(Bytes, bLarge ? 20 : 0);
		if (bDirectory)
		{
			Bytes.AddZeroed(14); // No comment, disk number, attributes or local header offset.
		}
		Bytes.Append(reinterpret_cast<const uint8*>(Name), sizeof(Name) - 1);
		if (bLarge)
		{
			Put16(Bytes, 1); // ZIP64 extended size field
			Put16(Bytes, 16);
			Put64(Bytes, Length);
			Put64(Bytes, Length);
		}
	}

	void MakeTrailer()
	{
		Tail.Reset();
		Put32(Tail, Descriptor);
		Put32(Tail, Crc);
		if (bLarge)
		{
			Put64(Tail, Length);
			Put64(Tail, Length);
		}
		else
		{
			Put32(Tail, static_cast<uint32>(Length));
			Put32(Tail, static_cast<uint32>(Length));
		}
		const int32 Prefix = Tail.Num();
		const int64 Offset = Head.Num() + Length + Prefix;
		MakeHeader(Tail, true);
		const int32 DirectorySize = Tail.Num() - Prefix;
		if (bLarge)
		{
			Put32(Tail, Zip64End);
			Put64(Tail, 44);
			Put16(Tail, 45);
			Put16(Tail, 45);
			Put64(Tail, 0);
			Put64(Tail, 1);
			Put64(Tail, 1);
			Put64(Tail, DirectorySize);
			Put64(Tail, Offset);
			Put32(Tail, Zip64Locator);
			Put32(Tail, 0);
			Put64(Tail, Offset + DirectorySize);
			Put32(Tail, 1);
		}
		Put32(Tail, EndRecord);
		Put32(Tail, 0);
		Put16(Tail, 1);
		Put16(Tail, 1);
		Put32(Tail, DirectorySize);
		Put32(Tail, bLarge ? MAX_uint32 : static_cast<uint32>(Offset));
		Put16(Tail, 0);
	}

	TUniquePtr<FArchive> File;
	const int64 Length;
	const bool bLarge;
	TArray<uint8> Head;
	TArray<uint8> Tail;
	int64 Position = 0;
	uint32 Crc = 0;
};

// Keep enough trailing data for one central header, its name, extra field, both comments and ZIP64 records.
constexpr int32 TailWindow = 320 * 1024;
constexpr int32 BlockSize = 64 * 1024;

/** @brief Resolves ZIP64 length overrides inside an already bounded central directory entry. */
bool MemberSizes(const uint8* Entry, uint64& Packed, uint64& Unpacked)
{
	Packed = Read32(Entry + 20);
	Unpacked = Read32(Entry + 24);
	if (Packed != MAX_uint32 && Unpacked != MAX_uint32)
	{
		return true;
	}
	const uint8* Extra = Entry + 46 + Read16(Entry + 28);
	int32 Remaining = Read16(Entry + 30);
	while (Remaining >= 4)
	{
		const uint16 Size = Read16(Extra + 2);
		if (Size > Remaining - 4)
		{
			return false;
		}
		if (Read16(Extra) == 1)
		{
			const bool bBoth = Unpacked == MAX_uint32 && Packed == MAX_uint32;
			if (Size < (bBoth ? 16 : 8))
			{
				return false;
			}
			if (Unpacked == MAX_uint32)
			{
				Unpacked = Read64(Extra + 4);
			}
			if (Packed == MAX_uint32)
			{
				Packed = Read64(Extra + (bBoth ? 12 : 4));
			}
			return true;
		}
		Remaining -= Size + 4;
		Extra += Size + 4;
	}
	return false;
}

/** @brief Extracts a single stored or deflated package into the exclusive caller path.
 * @details The HTTP thread owns Serialize until request completion or cancellation. The game thread
 * subsequently commits or discards the file. No path from a remote ZIP is ever passed to a file API.
 */
class FPackageReceiver final : public FPackageSink
{
public:
	FPackageReceiver(const FString& InPath, int64 InExpected, TUniquePtr<FArchive> InFile)
	    : Path(InPath)
	    , Expected(InExpected)
	    , File(MoveTemp(InFile))
	{
		SetIsSaving(true);
	}

	~FPackageReceiver() override
	{
		Discard();
	}

	void Serialize(void* Data, int64 Count) override
	{
		if (Count < 0 || Count > Limit() - Received)
		{
			SetError();
			return;
		}
		const uint8* Bytes = static_cast<const uint8*>(Data);
		while (Count > 0 && !IsError())
		{
			const int32 Chunk = static_cast<int32>(FMath::Min<int64>(Count, BlockSize));
			Buffer.Append(Bytes, Chunk);
			Received += Chunk;
			Bytes += Chunk;
			Count -= Chunk;
			if (!bStarted && !StartMember())
			{
				SetError();
				return;
			}
			if (bRaw || Buffer.Num() > TailWindow * 2)
			{
				const int32 Take = bRaw ? Buffer.Num() : Buffer.Num() - TailWindow;
				if (!Consume(Take))
				{
					SetError();
					return;
				}
				Buffer.RemoveAt(0, Take, EAllowShrinking::No);
			}
		}
	}

	int64 Commit(int64 ContentLength) override
	{
		if (IsError() || !bStarted || (Expected > 0 && Received != Expected) ||
		    (ContentLength > 0 && Received != ContentLength) || (!bRaw && !FinishMember()) ||
		    Written < int64(sizeof(Magic)) || !File->Close() || File->IsError())
		{
			return 0;
		}
		File.Reset();
		Path.Reset();
		return Written;
	}

	void Discard() override
	{
		if (bInflating)
		{
			inflateEnd(&Stream);
			bInflating = false;
		}
		File.Reset();
		if (!Path.IsEmpty())
		{
			IFileManager::Get().Delete(*Path, false, false, true);
			Path.Reset();
		}
	}

private:
	int64 Limit() const
	{
		// Allow for deflate framing and incompressible data above the loader's decoded limit.
		constexpr int64 MaxWire = PackageLimit + 1024LL * 1024 * 1024;
		return Expected > 0 ? FMath::Min(Expected, MaxWire) : MaxWire;
	}

	bool StartMember()
	{
		if (Buffer.Num() < int32(sizeof(Magic)))
		{
			return true;
		}
		const uint8* Header = Buffer.GetData();
		if (FMemory::Memcmp(Header, Magic, sizeof(Magic)) == 0)
		{
			bRaw = true;
			bStarted = true;
			return true;
		}
		if (Read32(Header) != LocalHeader)
		{
			return false;
		}
		if (Buffer.Num() < 30)
		{
			return true;
		}
		const int32 NameSize = Read16(Header + 26);
		HeaderSize = 30 + NameSize + Read16(Header + 28);
		if (Buffer.Num() < HeaderSize)
		{
			return true;
		}
		Flags = Read16(Header + 6);
		Method = Read16(Header + 8);
		if ((Flags & 0x41) != 0 || (Method != 0 && Method != 8) || NameSize < 5 ||
		    FMemory::Memcmp(Header + 30 + NameSize - 4, ".mod", 4) != 0)
		{
			return false;
		}
		if (Method == 8)
		{
			if (inflateInit2(&Stream, -MAX_WBITS) != Z_OK)
			{
				return false;
			}
			bInflating = true;
			Decoded.SetNumUninitialized(BlockSize);
		}
		Member.Append(Header + 30, NameSize);
		Buffer.RemoveAt(0, HeaderSize, EAllowShrinking::No);
		bStarted = true;
		return true;
	}

	bool Write(uint8* Data, int32 Count)
	{
		if (Written > PackageLimit - Count)
		{
			return false;
		}
		if (Written < int64(sizeof(Magic)))
		{
			const int32 Prefix = FMath::Min(Count, int32(sizeof(Magic)) - static_cast<int32>(Written));
			if (FMemory::Memcmp(Data, Magic + Written, Prefix) != 0)
			{
				return false;
			}
		}
		if (!bRaw)
		{
			Crc = static_cast<uint32>(crc32(Crc, Data, Count));
		}
		File->Serialize(Data, Count);
		Written += Count;
		return !File->IsError();
	}

	bool Consume(int32 Count)
	{
		if (!bInflating)
		{
			return Write(Buffer.GetData(), Count);
		}
		Stream.next_in = Buffer.GetData();
		Stream.avail_in = Count;
		while (Stream.avail_in != 0)
		{
			Stream.next_out = Decoded.GetData();
			Stream.avail_out = BlockSize;
			const int Status = inflate(&Stream, Z_NO_FLUSH);
			const int32 Produced = BlockSize - static_cast<int32>(Stream.avail_out);
			if ((Status != Z_OK && Status != Z_STREAM_END) || (Produced > 0 && !Write(Decoded.GetData(), Produced)))
			{
				return false;
			}
			if (Status == Z_STREAM_END)
			{
				bDeflateEnd = true;
				return Stream.avail_in == 0;
			}
		}
		return true;
	}

	// Locate a single non-spanned central directory. All offsets are relative to the retained wire tail.
	int32 DirectoryEnd() const
	{
		const uint8* Bytes = Buffer.GetData();
		for (int32 Pos = Buffer.Num() - 22; Pos >= 0 && Pos >= Buffer.Num() - 22 - int32(MAX_uint16); --Pos)
		{
			const uint8* End = Bytes + Pos;
			if (Read32(End) != EndRecord || Pos + 22 + Read16(End + 20) != Buffer.Num())
			{
				continue;
			}
			if (Read32(End + 4) != 0 || Read16(End + 8) != 1 || Read16(End + 10) != 1)
			{
				return INDEX_NONE;
			}
			if (Pos >= 76 && Read32(End - 20) == Zip64Locator)
			{
				const uint8* Large = End - 76;
				return Read32(Large) == Zip64End && Read64(Large + 32) == 1 ? Pos - 76 : INDEX_NONE;
			}
			return Pos;
		}
		return INDEX_NONE;
	}

	bool FinishMember()
	{
		const int32 End = DirectoryEnd();
		if (End < 46)
		{
			return false;
		}
		const uint8* Bytes = Buffer.GetData();
		const bool bLarge = Read32(Bytes + End) == Zip64End;
		const uint64 Size = bLarge ? Read64(Bytes + End + 40) : Read32(Bytes + End + 12);
		const uint64 Offset = bLarge ? Read64(Bytes + End + 48) : Read32(Bytes + End + 16);
		if (Size < 46 || Size > uint64(End) || Offset != uint64(Received - Buffer.Num() + End) - Size)
		{
			return false;
		}
		const int32 Start = End - static_cast<int32>(Size);
		const uint8* Entry = Bytes + Start;
		const int32 NameSize = Read16(Entry + 28);
		if (Read32(Entry) != CentralHeader || Read16(Entry + 8) != Flags || Read16(Entry + 10) != Method ||
		    Read32(Entry + 42) != 0 || NameSize != Member.Num() ||
		    uint64(46 + NameSize + Read16(Entry + 30) + Read16(Entry + 32)) != Size ||
		    FMemory::Memcmp(Member.GetData(), Entry + 46, NameSize) != 0)
		{
			return false;
		}

		uint64 Packed = 0;
		uint64 Unpacked = 0;
		if (!MemberSizes(Entry, Packed, Unpacked) || Packed > uint64(Received) || Unpacked > uint64(PackageLimit))
		{
			return false;
		}
		const int64 Left = HeaderSize + static_cast<int64>(Packed) - (Received - Buffer.Num());
		if (Left < 0 || Left > Start)
		{
			return false;
		}
		const int64 Gap = Start - Left;
		if (Flags & HasDescriptor)
		{
			const bool bSigned = Gap == 16 || Gap == 24;
			if ((!bSigned && Gap != 12 && Gap != 20) || (bSigned && Read32(Bytes + Left) != Descriptor))
			{
				return false;
			}
		}
		else if (Gap != 0)
		{
			return false;
		}
		return Consume(static_cast<int32>(Left)) && (!bInflating || bDeflateEnd) && uint64(Written) == Unpacked &&
		       Crc == Read32(Entry + 16);
	}

	FString Path;
	const int64 Expected;
	TUniquePtr<FArchive> File;
	TArray<uint8> Buffer;
	TArray<uint8> Decoded;
	TArray<uint8> Member;
	z_stream Stream{};
	int64 Received = 0;
	int64 Written = 0;
	int32 HeaderSize = 0;
	uint32 Crc = 0;
	uint16 Flags = 0;
	uint16 Method = 0;
	bool bStarted = false;
	bool bRaw = false;
	bool bInflating = false;
	bool bDeflateEnd = false;
};
} // namespace

TSharedPtr<FPackageSink> FPackageSink::Open(const FString& Path, int64 ExpectedBytes)
{
	IFileManager& Files = IFileManager::Get();
	if (Files.FileExists(*Path) || Files.DirectoryExists(*Path))
	{
		return nullptr;
	}
	TUniquePtr<FArchive> File(Files.CreateFileWriter(*Path, FILEWRITE_NoReplaceExisting));
	if (!File)
	{
		return nullptr;
	}
	return MakeShared<FPackageReceiver>(Path, ExpectedBytes, MoveTemp(File));
}

TSharedPtr<FPackageSource> FPackageSource::Open(const FString& Path)
{
	TUniquePtr<FArchive> File(IFileManager::Get().CreateFileReader(*Path, FILEREAD_Silent));
	if (!File || File->TotalSize() < int64(sizeof(Magic)) || File->TotalSize() > PackageLimit)
	{
		return nullptr;
	}
	uint8 Prefix[sizeof(Magic)];
	File->Serialize(Prefix, sizeof(Prefix));
	if (File->IsError() || FMemory::Memcmp(Prefix, Magic, sizeof(Prefix)) != 0)
	{
		return nullptr;
	}
	File->Seek(0);
	return MakeShared<FZipSource>(MoveTemp(File));
}
} // namespace Mod::Distribution::Nexus
