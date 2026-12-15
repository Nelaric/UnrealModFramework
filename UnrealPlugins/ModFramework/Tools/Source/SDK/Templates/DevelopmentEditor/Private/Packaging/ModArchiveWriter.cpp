// Copyright (c) 2026 Nelaric Contributors
#include "ModArchiveWriter.h"
#include "ModPackageFormat.h"

#include "Containers/StringConv.h"
#include "Dom/JsonObject.h"
#include "HAL/FileManager.h"
#include "Misc/Paths.h"
#include "Policies/CondensedJsonPrintPolicy.h"
#include "Serialization/Archive.h"
#include "Serialization/JsonSerializer.h"

THIRD_PARTY_INCLUDES_START
#include <openssl/sha.h>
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

FString HexDigest(const uint8* Bytes, int64 Size)
{
	uint8 Digest[SHA256_DIGEST_LENGTH];
	return SHA256(Bytes, static_cast<SIZE_T>(Size), Digest) ? BytesToHex(Digest, sizeof(Digest)).ToLower() : FString();
}

FString DigestText(const FString& Text)
{
	const FTCHARToUTF8 Bytes(*Text);
	return HexDigest(reinterpret_cast<const uint8*>(Bytes.Get()), Bytes.Length());
}

void WriteBytes(FArchive& Archive, const FTCHARToUTF8& Bytes)
{
	Archive.Serialize(const_cast<ANSICHAR*>(Bytes.Get()), Bytes.Length());
}

FString TransferFile(const FString& Filename, int64 Size, FArchive* Destination = nullptr)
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
		if (Destination)
		{
			Destination->Serialize(Buffer.GetData(), Count);
			if (Destination->IsError())
			{
				return {};
			}
		}
		Remaining -= Count;
	}
	uint8 Digest[SHA256_DIGEST_LENGTH];
	return SHA256_Final(Digest, &Context) == 1 ? BytesToHex(Digest, sizeof(Digest)).ToLower() : FString();
}

} // namespace

FString PackageJson(const TSharedRef<FJsonObject>& Object)
{
	FString Text;
	FJsonSerializer::Serialize(Object, TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&Text));
	return Text;
}

FString PackageFileDigest(const FString& Filename)
{
	return TransferFile(Filename, IFileManager::Get().FileSize(*Filename));
}

bool RecordPackageSource(const FString& Filename, const FString& Relative, TArray<TSharedPtr<FJsonValue>>& OutFiles)
{
	const int64 Size = IFileManager::Get().FileSize(*Filename);
	const FString Digest = TransferFile(Filename, Size);
	if (Digest.IsEmpty() || OutFiles.Num() == MaxEntries)
	{
		return false;
	}
	const auto Record = MakeShared<FJsonObject>();
	Record->SetStringField(TEXT("path"), Relative);
	Record->SetNumberField(TEXT("size"), Size);
	Record->SetStringField(TEXT("sha256"), Digest);
	OutFiles.Add(MakeShared<FJsonValueObject>(Record));
	return true;
}

FString PackageSourceDigest(TArray<TSharedPtr<FJsonValue>>& Files)
{
	Files.Sort(
	    [](const TSharedPtr<FJsonValue>& Left, const TSharedPtr<FJsonValue>& Right)
	    { return Left->AsObject()->GetStringField(TEXT("path")) < Right->AsObject()->GetStringField(TEXT("path")); });
	FString Text;
	FJsonSerializer::Serialize(Files, TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&Text));
	return DigestText(Text);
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
	bool bHasWasm = false, bHasContent = false;
	const TSharedPtr<FJsonObject>* Game = nullptr;
	if (Writer || !ReadGameIdentity(*Manifest, Game) || !ReadPrograms(*Manifest, bHasWasm, bHasContent) ||
	    bHasWasm != !WasmFile.IsEmpty() || Manifest->GetNumberField(TEXT("schemaVersion")) != WireVersion)
	{
		return Fail(OutError, TEXT("Invalid game identity, Mod implementations or payload declarations."));
	}
	if (bHasContent)
	{
		const auto& Target = Manifest->GetObjectField(TEXT("target"));
		if (!Target->TryGetStringField(TEXT("backend"), Backend) ||
		    (Backend != TEXT("Pak") && Backend != TEXT("IoStore")))
		{
			return Fail(OutError, TEXT("Missing or invalid Mod container backend."));
		}
	}
	const FString Text = PackageJson(Manifest);
	const FTCHARToUTF8 Bytes(*Text);
	ManifestSize = Bytes.Length();
	if (ManifestSize <= 0 || ManifestSize > MaxManifestSize ||
	    !IFileManager::Get().MakeDirectory(*FPaths::GetPath(Destination), true))
	{
		return Fail(OutError, TEXT("Invalid Mod manifest size or package output directory."));
	}
	ManifestDigest = HexDigest(reinterpret_cast<const uint8*>(Bytes.Get()), Bytes.Length());
	Writer.Reset(IFileManager::Get().CreateFileWriter(*Partial, FILEWRITE_NoReplaceExisting));
	bOwnsPartial = Writer.IsValid();
	if (!Writer || ManifestDigest.IsEmpty())
	{
		return Fail(OutError, TEXT("Could not open the temporary package."));
	}
	uint8 Header[HeaderSize]{};
	Writer->Serialize(Header, sizeof(Header));
	WriteBytes(*Writer, Bytes);
	if (bHasWasm)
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
		const FString Digest = HexDigest(Code.GetData(), Size);
		if (Digest.IsEmpty())
		{
			return Fail(OutError, TEXT("Could not hash the compiled WASM module."));
		}
		WasmEntry = MakeShared<FJsonObject>();
		WasmEntry->SetStringField(TEXT("path"), WasmPath);
		WasmEntry->SetNumberField(TEXT("size"), Size);
		WasmEntry->SetStringField(TEXT("sha256"), Digest);
		Writer->Serialize(Code.GetData(), Size);
		++EntryCount;
	}
	return !Writer->IsError() || Fail(OutError, TEXT("Could not write the shared Mod payload."));
}

bool FModArchiveWriter::AddContent(const FString& Stage, const FString& ProjectName, const FString& PluginName,
                                   FString& OutError)
{
	if (!Writer || Backend.IsEmpty() || !ContentEntries.IsEmpty() || Stage.IsEmpty())
	{
		return Fail(OutError, TEXT("Expected one cook for a Mod with assets."));
	}
	const bool bIoStore = Backend == TEXT("IoStore");
	const FString ContainerRoot = ModContentRoot(ProjectName, PluginName) + TEXT("Paks/");
	TArray<FString> Files;
	IFileManager::Get().FindFilesRecursive(Files, *Stage, TEXT("*"), true, false);
	Files.Sort([](const FString& Left, const FString& Right)
	           { return Left.Compare(Right, ESearchCase::CaseSensitive) < 0; });
	TArray<TSharedPtr<FJsonValue>> Entries;
	TSet<FString> Paks, Tocs, Data, Signatures, Names;
	const auto WriteEntry = [&](const FString& File, const FString& Name)
	{
		const int64 Size = IFileManager::Get().FileSize(*File);
		const int64 Offset = Writer->Tell();
		if (Size <= 0 || Offset < 0 || Size > MaxArchiveSize - Offset || EntryCount == MaxEntries)
		{
			return Fail(OutError, TEXT("A staged payload exceeds the Mod package limits."));
		}
		const FString Digest = TransferFile(File, Size, Writer.Get());
		if (Digest.IsEmpty())
		{
			return Fail(OutError, TEXT("Could not write the staged payload ") + File);
		}
		const auto Entry = MakeShared<FJsonObject>();
		Entry->SetStringField(TEXT("path"), Name);
		Entry->SetNumberField(TEXT("size"), Size);
		Entry->SetStringField(TEXT("sha256"), Digest);
		Entries.Add(MakeShared<FJsonValueObject>(Entry));
		++EntryCount;
		return true;
	};

	for (const FString& File : Files)
	{
		FString Normalized = File;
		FPaths::NormalizeFilename(Normalized);
		const FString Filename = FPaths::GetCleanFilename(Normalized);
		if (!FPaths::MakePathRelativeTo(Normalized, *(Stage + TEXT("/"))) ||
		    !Normalized.Equals(ContainerRoot + Filename, ESearchCase::CaseSensitive))
		{
			return Fail(OutError, TEXT("Unexpected staged file outside the Mod container root: ") + File);
		}
		const FString Type = FPaths::GetExtension(Normalized).ToLower();
		if (Type != TEXT("pak") && Type != TEXT("utoc") && Type != TEXT("ucas") && Type != TEXT("sig"))
		{
			return Fail(OutError, TEXT("Unexpected loose Mod payload: ") + File);
		}
		const FString Name = TEXT("Content/") + Filename;
		if (!ValidRelativePath(Name) || FTCHARToUTF8(*Name).Length() > 512 || Names.Contains(Name.ToLower()))
		{
			return Fail(OutError, TEXT("Unexpected staged Mod container ") + File);
		}
		Names.Add(Name.ToLower());
		const FString Stem = Name.LeftChop(Type.Len() + 1).ToLower();
		TSet<FString>& Containers = Type == TEXT("pak")    ? Paks
		                            : Type == TEXT("utoc") ? Tocs
		                            : Type == TEXT("ucas") ? Data
		                                                   : Signatures;
		Containers.Add(Stem);
		if (!WriteEntry(File, Name))
		{
			return false;
		}
	}
	if (Paks.IsEmpty() || Paks.Num() > MaxContainers || bIoStore != !Tocs.IsEmpty() || Data.Num() != Tocs.Num() ||
	    !Paks.Includes(Tocs) || !Paks.Includes(Signatures) || !Tocs.Includes(Data))
	{
		return Fail(OutError, TEXT("Cook did not stage a complete set of containers for the Mod."));
	}
	ContentEntries = MoveTemp(Entries);
	return true;
}

bool FModArchiveWriter::Commit(TSharedRef<FJsonObject> Result, FString& OutError)
{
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
	if ((!WasmEntry && ContentEntries.IsEmpty()) || Backend.IsEmpty() != ContentEntries.IsEmpty() ||
	    Bytes.Length() > MaxIndexSize || IndexOffset < HeaderSize + ManifestSize || Size > MaxArchiveSize)
	{
		return Fail(OutError, TEXT("The Mod archive is incomplete or exceeds the package limits."));
	}
	WriteBytes(*Writer, Bytes);
	Writer->Seek(0);
	uint8 Header[HeaderSize];
	EncodeHeader({uint64(ManifestSize), uint64(IndexOffset), uint64(Bytes.Length())}, Header);
	Writer->Serialize(Header, sizeof(Header));
	if (Writer->IsError() || !Writer->Close())
	{
		return Fail(OutError, TEXT("Could not finish writing the package index."));
	}
	Writer.Reset();
	const FString Digest = TransferFile(Partial, Size);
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
