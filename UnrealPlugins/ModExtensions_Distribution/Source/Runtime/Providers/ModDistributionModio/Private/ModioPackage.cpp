// Copyright (c) 2026 Nelaric Contributors
// Stream one UMF package through mod.io's ZIP-only file interface without an intermediate local archive.
#include "ModioPackage.h"

#include "HAL/FileManager.h"
#include "Misc/ScopeLock.h"

THIRD_PARTY_INCLUDES_START
#include <zlib.h>
THIRD_PARTY_INCLUDES_END

namespace Mod::Distribution::Modio
{
namespace
{
constexpr int64 MaxZipBytes = 20LL * 1024 * 1024 * 1024;
constexpr int64 MaxPackageBytes = 64LL * 1024 * 1024 * 1024;
constexpr int32 HeaderBytes = 30;
constexpr uint32 LocalSignature = 0x04034b50;
constexpr uint32 DirectorySignature = 0x02014b50;
constexpr uint32 EndSignature = 0x06054b50;
constexpr ANSICHAR EntryName[] = "package.mod";
constexpr uint16 NameBytes = sizeof(EntryName) - 1;

// ZIP fields are unsigned and little-endian, including on hosts with stricter alignment.
template <typename T> T ReadLittle(const uint8* Bytes)
{
	T Value = 0;
	for (int32 Index = sizeof(T) - 1; Index >= 0; --Index)
	{
		Value = static_cast<T>((Value << 8) | Bytes[Index]);
	}
	return Value;
}

template <typename T> void AppendLittle(TArray<uint8>& Bytes, T Value)
{
	for (uint32 Index = 0; Index < sizeof(T); ++Index)
	{
		Bytes.Add(static_cast<uint8>(Value >> (Index * 8)));
	}
}

void BuildZipRecords(int64 Size, uint32 Crc, TArray<uint8>& Header, TArray<uint8>& Footer)
{
	// Reserve 0xffffffff for ZIP64, including when just the directory offset overflows.
	const bool bZip64 = Size + HeaderBytes + NameBytes >= MAX_uint32;
	const uint16 Version = bZip64 ? 45 : 20;
	const uint32 Length = bZip64 ? MAX_uint32 : static_cast<uint32>(Size);
	AppendLittle(Header, LocalSignature);
	AppendLittle(Header, Version);
	AppendLittle<uint16>(Header, 0);          // Flags
	AppendLittle<uint16>(Header, 0);          // Stored
	AppendLittle<uint32>(Header, 0x00210000); // DOS epoch
	AppendLittle(Header, Crc);
	AppendLittle(Header, Length);
	AppendLittle(Header, Length);
	AppendLittle(Header, NameBytes);
	AppendLittle<uint16>(Header, bZip64 ? 20 : 0);

	AppendLittle(Footer, DirectorySignature);
	AppendLittle(Footer, Version);
	Footer.Append(Header.GetData() + 4, Header.Num() - 4);
	Footer.AddZeroed(16); // No comment, other disks, attributes or local header offset.
	Header.Append(reinterpret_cast<const uint8*>(EntryName), NameBytes);
	if (bZip64)
	{
		AppendLittle<uint16>(Header, 1);
		AppendLittle<uint16>(Header, 16);
		AppendLittle<uint64>(Header, Size);
		AppendLittle<uint64>(Header, Size);
	}
	Footer.Append(Header.GetData() + HeaderBytes, Header.Num() - HeaderBytes);
	const uint64 DirectoryOffset = Header.Num() + Size;
	const uint32 DirectorySize = Footer.Num();
	if (bZip64)
	{
		AppendLittle<uint32>(Footer, 0x06064b50);
		AppendLittle<uint64>(Footer, 44);
		AppendLittle(Footer, Version);
		AppendLittle(Footer, Version);
		Footer.AddZeroed(8);
		AppendLittle<uint64>(Footer, 1);
		AppendLittle<uint64>(Footer, 1);
		AppendLittle<uint64>(Footer, DirectorySize);
		AppendLittle(Footer, DirectoryOffset);
		AppendLittle<uint32>(Footer, 0x07064b50);
		AppendLittle<uint32>(Footer, 0);
		AppendLittle(Footer, DirectoryOffset + DirectorySize);
		AppendLittle<uint32>(Footer, 1);
	}
	AppendLittle(Footer, EndSignature);
	Footer.AddZeroed(4);
	AppendLittle<uint16>(Footer, 1);
	AppendLittle<uint16>(Footer, 1);
	AppendLittle(Footer, DirectorySize);
	AppendLittle<uint32>(Footer, bZip64 ? MAX_uint32 : static_cast<uint32>(DirectoryOffset));
	AppendLittle<uint16>(Footer, 0);
}

bool ReadSizes(const TArray<uint8>& Header, int64& Packed, int64& Unpacked)
{
	Packed = ReadLittle<uint32>(&Header[18]);
	Unpacked = ReadLittle<uint32>(&Header[22]);
	if (Packed != MAX_uint32 && Unpacked != MAX_uint32)
	{
		return true;
	}
	int32 Offset = HeaderBytes + ReadLittle<uint16>(&Header[26]);
	while (Offset + 4 <= Header.Num())
	{
		const uint16 Tag = ReadLittle<uint16>(&Header[Offset]);
		const uint16 Size = ReadLittle<uint16>(&Header[Offset + 2]);
		Offset += 4;
		if (Offset + Size > Header.Num())
		{
			return false;
		}
		if (Tag == 1)
		{
			const int32 Needed = (Unpacked == MAX_uint32 ? 8 : 0) + (Packed == MAX_uint32 ? 8 : 0);
			if (Size < Needed)
			{
				return false;
			}
			if (Unpacked == MAX_uint32)
			{
				Unpacked = static_cast<int64>(ReadLittle<uint64>(&Header[Offset]));
				Offset += 8;
			}
			if (Packed == MAX_uint32)
			{
				Packed = static_cast<int64>(ReadLittle<uint64>(&Header[Offset]));
			}
			return true;
		}
		Offset += Size;
	}
	return false;
}
} // namespace

bool FPackageUpload::Prepare(const FString& Path)
{
	Input.Reset(IFileManager::Get().CreateFileReader(*Path));
	if (!Input || Input->TotalSize() <= 0 || Input->TotalSize() > MaxZipBytes)
	{
		return false;
	}
	// The ZIP format requires a CRC. It is never used as a mod identifier or published as a mod hash.
	TArray<uint8> Buffer;
	Buffer.SetNumUninitialized(1024 * 1024);
	uint32 Crc = 0;
	for (int64 Remaining = Input->TotalSize(); Remaining > 0;)
	{
		if (bCancelled.Load())
		{
			return false;
		}
		const int32 Count = static_cast<int32>(FMath::Min<int64>(Remaining, Buffer.Num()));
		Input->Serialize(Buffer.GetData(), Count);
		if (Input->IsError())
		{
			return false;
		}
		Crc = static_cast<uint32>(::crc32(Crc, Buffer.GetData(), Count));
		Remaining -= Count;
	}
	BuildZipRecords(Input->TotalSize(), Crc, Header, Footer);
	return Size() <= MaxZipBytes;
}

int64 FPackageUpload::Size() const
{
	return Header.Num() + Input->TotalSize() + Footer.Num();
}

void FPackageUpload::Cancel()
{
	bCancelled.Store(true);
}

bool FPackageUpload::ReadPart(int64 Offset, TArray<uint8>& Out)
{
	if (bCancelled.Load() || Offset < 0 || Offset >= Size())
	{
		return false;
	}
	const int64 End = FMath::Min<int64>(Offset + PartBytes, Size());
	const int64 DirectoryOffset = Header.Num() + Input->TotalSize();
	Out.Reset(static_cast<int32>(End - Offset));
	if (Offset < Header.Num())
	{
		Out.Append(Header.GetData() + Offset, static_cast<int32>(Header.Num() - Offset));
		Offset = Header.Num();
	}
	if (Offset < DirectoryOffset)
	{
		const int32 Count = static_cast<int32>(FMath::Min(End, DirectoryOffset) - Offset);
		Input->Seek(Offset - Header.Num());
		const int32 Start = Out.AddUninitialized(Count);
		Input->Serialize(Out.GetData() + Start, Count);
		if (Input->IsError())
		{
			return false;
		}
		Offset += Count;
	}
	if (Offset < End)
	{
		Out.Append(Footer.GetData() + (Offset - DirectoryOffset), static_cast<int32>(End - Offset));
	}
	return !bCancelled.Load();
}

/** @brief Incremental single-entry reader. Archive names are inspected only
 * for the .mod suffix.
 */
struct FPackageDownload::FEntry
{
	FString Path;
	int64 ExpectedBytes;
	int64 Received = 0;
	int64 Remaining = 0;
	int64 Unpacked = 0;
	int64 Written = 0;
	int32 Required = HeaderBytes;
	TArray<uint8> Header;
	TArray<uint8> Footer;
	TUniquePtr<FArchive> Output;
	uint32 Crc = 0;
	z_stream Decoder{};
	bool bDeflate = false;
	bool bEnded = false;

	FEntry(FString InPath, int64 InSize) : Path(MoveTemp(InPath)), ExpectedBytes(InSize)
	{
	}

	~FEntry()
	{
		if (bDeflate)
		{
			::inflateEnd(&Decoder);
		}
		if (Output)
		{
			Output.Reset();
			IFileManager::Get().Delete(*Path, false, false, true);
		}
	}

	bool Open()
	{
		const uint16 Flags = ReadLittle<uint16>(&Header[6]);
		const uint16 Method = ReadLittle<uint16>(&Header[8]);
		const uint16 NameSize = ReadLittle<uint16>(&Header[26]);
		// Require known local sizes to bound the decode without trusting a trailing descriptor.
		if ((Flags & 0x0009) != 0 || (Method != 0 && Method != 8) || NameSize < 5 ||
		    FCStringAnsi::Strnicmp(reinterpret_cast<const ANSICHAR*>(&Header[HeaderBytes + NameSize - 4]), ".mod", 4) ||
		    !ReadSizes(Header, Remaining, Unpacked) || Remaining <= 0 || Remaining > ExpectedBytes - Header.Num() ||
		    Unpacked <= 0 || Unpacked > MaxPackageBytes || (Method == 0 && Remaining != Unpacked))
		{
			return false;
		}
		if (Method == 8)
		{
			if (inflateInit2(&Decoder, -MAX_WBITS) != Z_OK)
			{
				return false;
			}
			bDeflate = true;
		}
		// The dispatcher may have reserved the destination with an empty file. Never replace a nonempty file.
		IFileManager& Files = IFileManager::Get();
		const uint32 FlagsToWrite = Files.FileSize(*Path) == 0 ? FILEWRITE_None : FILEWRITE_NoReplaceExisting;
		Output.Reset(Files.CreateFileWriter(*Path, FlagsToWrite));
		return Output.IsValid();
	}

	bool Write(uint8* Bytes, int32 Count)
	{
		if (Count > Unpacked - Written)
		{
			return false;
		}
		Output->Serialize(Bytes, Count);
		Crc = static_cast<uint32>(::crc32(Crc, Bytes, Count));
		Written += Count;
		return !Output->IsError();
	}

	bool Inflate(uint8* Bytes, int32 Count)
	{
		if (bEnded)
		{
			return false;
		}
		Decoder.next_in = Bytes;
		Decoder.avail_in = Count;
		uint8 Buffer[32768];
		do
		{
			Decoder.next_out = Buffer;
			Decoder.avail_out = sizeof(Buffer);
			const int Status = ::inflate(&Decoder, Z_NO_FLUSH);
			if (Status == Z_BUF_ERROR && !Decoder.avail_in)
			{
				break;
			}
			if ((Status != Z_OK && Status != Z_STREAM_END) || !Write(Buffer, sizeof(Buffer) - Decoder.avail_out))
			{
				return false;
			}
			if (Status == Z_STREAM_END)
			{
				bEnded = true;
				return Decoder.avail_in == 0;
			}
		} while (Decoder.avail_in || !Decoder.avail_out);
		return true;
	}

	bool Consume(uint8* Bytes, int64 Length)
	{
		if (Length < 0 || ExpectedBytes <= 0 || ExpectedBytes > MaxZipBytes || Length > ExpectedBytes - Received)
		{
			return false;
		}
		Received += Length;
		while (Length > 0 && !Output)
		{
			const int32 Take = static_cast<int32>(FMath::Min<int64>(Length, Required - Header.Num()));
			Header.Append(Bytes, Take);
			Bytes += Take;
			Length -= Take;
			if (Header.Num() < Required)
			{
				return true;
			}
			if (Header.Num() == HeaderBytes)
			{
				if (ReadLittle<uint32>(Header.GetData()) != LocalSignature)
				{
					return false;
				}
				Required += ReadLittle<uint16>(&Header[26]) + ReadLittle<uint16>(&Header[28]);
			}
			if (Header.Num() == Required && !Open())
			{
				return false;
			}
		}
		while (Length > 0 && Remaining > 0)
		{
			const int32 Count = static_cast<int32>(FMath::Min<int64>(FMath::Min(Length, Remaining), 1024 * 1024));
			if (!(bDeflate ? Inflate(Bytes, Count) : Write(Bytes, Count)))
			{
				return false;
			}
			Bytes += Count;
			Length -= Count;
			Remaining -= Count;
		}
		if (Length > 512 * 1024 - Footer.Num())
		{
			return false;
		}
		Footer.Append(Bytes, static_cast<int32>(Length));
		return true;
	}

	bool Close()
	{
		if (!Output || Received != ExpectedBytes || Remaining || Written != Unpacked || (bDeflate && !bEnded) ||
		    Crc != ReadLittle<uint32>(&Header[14]) || Footer.Num() < 46 + 22 ||
		    ReadLittle<uint32>(Footer.GetData()) != DirectorySignature || ReadLittle<uint32>(&Footer[16]) != Crc)
		{
			return false;
		}
		// EOCD can be followed by at most a 65535-byte archive comment.
		for (int32 Index = Footer.Num() - 22; Index >= FMath::Max(46, Footer.Num() - 22 - 65535); --Index)
		{
			if (ReadLittle<uint32>(&Footer[Index]) == EndSignature &&
			    ReadLittle<uint16>(&Footer[Index + 20]) == Footer.Num() - Index - 22)
			{
				if (ReadLittle<uint16>(&Footer[Index + 10]) != 1 || !Output->Close() || Output->IsError())
				{
					return false;
				}
				Output.Reset();
				return true;
			}
		}
		return false;
	}
};

FPackageDownload::FPackageDownload(FString Path, int64 ExpectedBytes)
    : Entry(MakeUnique<FEntry>(MoveTemp(Path), ExpectedBytes))
{
	SetIsSaving(true);
}

FPackageDownload::~FPackageDownload() = default;

void FPackageDownload::Serialize(void* Data, int64 Length)
{
	FScopeLock Lock(&Mutex);
	if (!Entry || IsError() || !Entry->Consume(static_cast<uint8*>(Data), Length))
	{
		SetError();
	}
}

bool FPackageDownload::Commit()
{
	FScopeLock Lock(&Mutex);
	const bool bCommitted = Entry && !IsError() && Entry->Close();
	Entry.Reset();
	return bCommitted;
}

void FPackageDownload::Discard()
{
	FScopeLock Lock(&Mutex);
	Entry.Reset();
}
} // namespace Mod::Distribution::Modio
