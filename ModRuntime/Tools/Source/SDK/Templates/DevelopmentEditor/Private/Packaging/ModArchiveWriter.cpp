// Copyright (c) 2026 Nelaric Contributors
/** @file ModArchiveWriter.cpp
 * @brief Publishes portable archives from the DevelopmentEditor SDK.
 */
#include "ModArchiveWriter.h"
#include "ModPortableContent.h"
#include "ModPackageFormat.h"

#include "Containers/StringConv.h"
#include "Dom/JsonObject.h"
#include "HAL/FileManager.h"
#include "Misc/Paths.h"
#include "Policies/CondensedJsonPrintPolicy.h"
#include "Serialization/Archive.h"
#include "Serialization/JsonSerializer.h"

THIRD_PARTY_INCLUDES_START
// OpenSSL forward-declares UI, a namespace in UE's ObjectMacros.h.
#pragma push_macro("UI")
#undef UI
#define UI UMFOpenSSLUI
#include <openssl/sha.h>
#pragma pop_macro("UI")
THIRD_PARTY_INCLUDES_END

namespace Mod::Editor
{
namespace
{
using namespace Mod::PackageWire;
constexpr int64 ChunkSize = 1024 * 1024;

bool Fail(FString& OutError, const FString& Message)
{
	OutError = Message;
	return false;
}

FString DigestText(const FTCHARToUTF8& Bytes)
{
	return ModContent::Digest(MakeArrayView(reinterpret_cast<const uint8*>(Bytes.Get()), Bytes.Length()));
}

void WriteBytes(FArchive& Archive, const FTCHARToUTF8& Bytes)
{
	Archive.Serialize(const_cast<ANSICHAR*>(Bytes.Get()), Bytes.Length());
}

FString HashSourceFile(const FString& Filename, int64 Size)
{
	TUniquePtr<FArchive> Input(IFileManager::Get().CreateFileReader(*Filename));
	if (!Input || Size < 0 || Size > MaxArchiveSize || Input->TotalSize() != Size)
	{
		return {};
	}
	SHA256_CTX Context;
	if (SHA256_Init(&Context) != 1)
	{
		return {};
	}
	TArray<uint8> Buffer;
	Buffer.SetNumUninitialized(static_cast<int32>(FMath::Min(Size, ChunkSize)));
	for (int64 Remaining = Size; Remaining > 0;)
	{
		const int64 Count = FMath::Min(Remaining, ChunkSize);
		Input->Serialize(Buffer.GetData(), Count);
		if (Input->IsError() || SHA256_Update(&Context, Buffer.GetData(), static_cast<SIZE_T>(Count)) != 1)
		{
			return {};
		}
		Remaining -= Count;
	}
	uint8 Digest[SHA256_DIGEST_LENGTH];
	return SHA256_Final(Digest, &Context) == 1 ? BytesToHex(Digest, sizeof(Digest)).ToLower() : FString();
}

TSharedRef<FJsonObject> MakePayloadDescriptor(const FString& Path, int64 Size, const FString& Digest)
{
	const auto Record = MakeShared<FJsonObject>();
	Record->SetStringField(TEXT("path"), Path);
	Record->SetNumberField(TEXT("size"), Size);
	Record->SetStringField(TEXT("sha256"), Digest);
	return Record;
}

bool AppendSourceRecord(const FString& Path, int64 Size, const FString& Digest, TArray<TSharedPtr<FJsonValue>>& Records)
{
	if (Digest.IsEmpty() || Records.Num() >= MaxEntries)
	{
		return false;
	}
	Records.Add(MakeShared<FJsonValueObject>(MakePayloadDescriptor(Path, Size, Digest)));
	return true;
}
} // namespace

FString PackageJson(const TSharedRef<FJsonObject>& Object)
{
	FString Text;
	if (!FJsonSerializer::Serialize(Object, TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&Text)))
	{
		return {};
	}
	return Text;
}

bool RecordPackageSource(const FString& Filename, const FString& Relative, TArray<TSharedPtr<FJsonValue>>& OutFiles)
{
	const int64 Size = IFileManager::Get().FileSize(*Filename);
	return AppendSourceRecord(Relative, Size, HashSourceFile(Filename, Size), OutFiles);
}

bool RecordPackageSource(TConstArrayView<uint8> Bytes, const FString& Relative,
                         TArray<TSharedPtr<FJsonValue>>& OutFiles)
{
	return !Bytes.IsEmpty() && Bytes.Num() <= ModContent::MaxSectionSize &&
	       AppendSourceRecord(Relative, Bytes.Num(), ModContent::Digest(Bytes), OutFiles);
}

FString PackageSourceDigest(TArray<TSharedPtr<FJsonValue>>& Files)
{
	Files.Sort(
	    [](const TSharedPtr<FJsonValue>& Left, const TSharedPtr<FJsonValue>& Right)
	    { return Left->AsObject()->GetStringField(TEXT("path")) < Right->AsObject()->GetStringField(TEXT("path")); });
	FString Text;
	if (!FJsonSerializer::Serialize(Files, TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&Text)))
	{
		return {};
	}
	return DigestText(FTCHARToUTF8(*Text));
}

FModArchiveWriter::FModArchiveWriter(const FString& OutputFile, const FString& TaskDirectory)
    : Destination(OutputFile),
      Partial(OutputFile + TEXT(".") + FPaths::GetCleanFilename(TaskDirectory) + TEXT(".partial"))
{
}

FModArchiveWriter::~FModArchiveWriter()
{
	Writer.Reset();
	if (bOwnsPartial)
	{
		IFileManager::Get().Delete(*Partial, false, false, true);
	}
}

bool FModArchiveWriter::Begin(const TSharedRef<FJsonObject>& Manifest, const FString& WasmFile, FString& OutError)
{
	FArchivePrograms Programs;
	const uint8 Version = Manifest->HasField(TEXT("portableContent")) ? WireVersion : LegacyWireVersion;
	const TSharedPtr<FJsonObject>* Game = nullptr;
	if (Writer || ManifestSize != 0 || !ReadGameIdentity(*Manifest, Game) ||
	    !ReadPrograms(*Manifest, Version, Programs) || Programs.bCooked || Programs.bWasm != !WasmFile.IsEmpty())
	{
		return Fail(OutError, TEXT("Invalid game identity, Mod implementations or payload declarations."));
	}
	ContractDigest = MoveTemp(Programs.ContractDigest);
	const FString Text = PackageJson(Manifest);
	const FTCHARToUTF8 Bytes(*Text);
	ManifestSize = Bytes.Length();
	if (ManifestSize <= 0 || ManifestSize > MaxManifestSize ||
	    !IFileManager::Get().MakeDirectory(*FPaths::GetPath(Destination), true))
	{
		return Fail(OutError, TEXT("Invalid Mod manifest size or package output directory."));
	}
	ManifestDigest = DigestText(Bytes);
	Writer.Reset(IFileManager::Get().CreateFileWriter(*Partial, FILEWRITE_NoReplaceExisting));
	bOwnsPartial = Writer.IsValid();
	if (!Writer || ManifestDigest.IsEmpty())
	{
		return Fail(OutError, TEXT("Could not open the temporary package."));
	}
	uint8 Header[HeaderSize]{};
	Writer->Serialize(Header, sizeof(Header));
	WriteBytes(*Writer, Bytes);
	if (Programs.bWasm)
	{
		// Use one snapshot for both the program descriptor and the serialized bytes.
		TUniquePtr<FArchive> File(IFileManager::Get().CreateFileReader(*WasmFile));
		const int64 Size = File ? File->TotalSize() : 0;
		if (Size < 8 || Size > MaxWasmSize)
		{
			return Fail(OutError, TEXT("Missing or oversized compiler output."));
		}
		TArray<uint8> Code;
		Code.SetNumUninitialized(static_cast<int32>(Size));
		File->Serialize(Code.GetData(), Size);
		if (File->IsError() || !IsWasm(Code))
		{
			return Fail(OutError, TEXT("The compiler output is not a standard WASM module."));
		}
		const FString Digest = ModContent::Digest(Code);
		if (Digest.IsEmpty())
		{
			return Fail(OutError, TEXT("Could not hash the compiled WASM module."));
		}
		WasmEntry = MakePayloadDescriptor(WasmPath, Size, Digest);
		Writer->Serialize(Code.GetData(), Size);
	}
	return !Writer->IsError() || Fail(OutError, TEXT("Could not write the shared Mod payload."));
}

bool FModArchiveWriter::AddPortableContent(const ModContent::FPortablePayload& Payload, FString& OutError)
{
	if (!Writer || Writer->IsError() || ContractDigest.IsEmpty() || !ContentEntries.IsEmpty() ||
	    !ContractDigest.Equals(Payload.ContractDigest, ESearchCase::CaseSensitive))
	{
		return Fail(OutError, TEXT("Expected one source and portable pair for the declared Mod content contract."));
	}
	// Record exactly the immutable snapshots supplied by the compiler. No
	// filesystem walk can substitute a different source or IR after hashing.
	if (!RecordPackageSource(Payload.Source, SourcePath, ContentEntries) ||
	    !RecordPackageSource(Payload.Portable, PortablePath, ContentEntries))
	{
		return Fail(OutError, TEXT("Missing, oversized or unreadable Mod content section."));
	}
	Writer->Serialize(const_cast<uint8*>(Payload.Source.GetData()), Payload.Source.Num());
	Writer->Serialize(const_cast<uint8*>(Payload.Portable.GetData()), Payload.Portable.Num());
	return !Writer->IsError() || Fail(OutError, TEXT("Could not write both Mod content sections."));
}

bool FModArchiveWriter::Commit(TSharedRef<FJsonObject> Result, FString& OutError)
{
	if (!Writer || Writer->IsError() || (ContractDigest.IsEmpty() ? !WasmEntry : ContentEntries.Num() != 2))
	{
		return Fail(OutError, TEXT("Missing declared Mod payloads or incomplete output."));
	}
	const auto Index = MakeShared<FJsonObject>();
	Index->SetStringField(TEXT("manifestSha256"), ManifestDigest);
	if (WasmEntry)
	{
		Index->SetObjectField(TEXT("wasm"), WasmEntry);
	}
	if (!ContentEntries.IsEmpty())
	{
		Index->SetArrayField(TEXT("entries"), ContentEntries);
	}
	const FString IndexText = PackageJson(Index);
	const FTCHARToUTF8 Bytes(*IndexText);
	const int64 IndexOffset = Writer->Tell();
	const int64 Size = IndexOffset + Bytes.Length();
	const int32 IndexLimit = ContractDigest.IsEmpty() ? MaxIndexSize : MaxPortableIndexSize;
	if (Bytes.Length() <= 0 || Bytes.Length() > IndexLimit || IndexOffset < HeaderSize + ManifestSize ||
	    Size > MaxArchiveSize)
	{
		return Fail(OutError, TEXT("The Mod archive is incomplete or exceeds the package limits."));
	}
	WriteBytes(*Writer, Bytes);
	Writer->Seek(0);
	uint8 Header[HeaderSize];
	const uint8 Version = ContractDigest.IsEmpty() ? LegacyWireVersion : WireVersion;
	EncodeHeader({uint64(ManifestSize), uint64(IndexOffset), uint64(Bytes.Length()), Version}, Header);
	Writer->Serialize(Header, sizeof(Header));
	if (Writer->IsError() || !Writer->Close())
	{
		return Fail(OutError, TEXT("Could not finish writing the package index."));
	}
	Writer.Reset();
	const FString Digest = HashSourceFile(Partial, Size);
	if (Digest.IsEmpty() || !IFileManager::Get().Move(*Destination, *Partial, false, false, false, true))
	{
		return Fail(OutError, TEXT("Could not publish the completed Mod archive to ") + Destination);
	}
	bOwnsPartial = false;
	Result->SetStringField(TEXT("artifact"), Destination);
	Result->SetStringField(TEXT("sha256"), Digest);
	Result->SetNumberField(TEXT("size"), Size);
	return true;
}
} // namespace Mod::Editor
