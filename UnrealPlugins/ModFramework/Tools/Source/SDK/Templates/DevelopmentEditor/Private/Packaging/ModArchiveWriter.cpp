// Copyright (c) 2026 Nelaric Contributors
/** @file ModArchiveWriter.cpp
 * @brief Write program and content sections in UMFMOD v1 order.
 */
#include "ModArchiveWriter.h"
#if UMF_WITH_PORTABLE_CONTENT
#include "ModPortableContent.h"
#endif
#include "ModPackageFormat.h"

#include "Containers/StringConv.h"
#include "Dom/JsonObject.h"
#include "HAL/CriticalSection.h"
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

FString PackageTextDigest(const FString& Text)
{
	return DigestText(Text);
}

FString PackageFileDigest(const FString& Filename)
{
	return TransferFile(Filename, IFileManager::Get().FileSize(*Filename));
}

bool RecordPackageSource(const FString& Filename, const FString& Relative, TArray<TSharedPtr<FJsonValue>>& OutFiles)
{
	const int64 Size = IFileManager::Get().FileSize(*Filename);
	return AppendSourceRecord(Relative, Size, TransferFile(Filename, Size), OutFiles);
}

#if UMF_WITH_PORTABLE_CONTENT
bool RecordPackageSource(TConstArrayView<uint8> Bytes, const FString& Relative,
                         TArray<TSharedPtr<FJsonValue>>& OutFiles)
{
	return !Bytes.IsEmpty() && Bytes.Num() <= ModContent::MaxSectionSize &&
	       AppendSourceRecord(Relative, Bytes.Num(), ModContent::Digest(Bytes), OutFiles);
}
#endif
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

bool FModArchiveWriter::Begin(const TSharedRef<FJsonObject>& Manifest, TConstArrayView<FProgramOutput> Programs,
                              FString& OutError)
{
	const TSharedPtr<FJsonObject>* Game = nullptr;
	if (Writer || ManifestSize != 0 || !ReadGameIdentity(*Manifest, Game) || !ReadPrograms(*Manifest, ProgramLayout) ||
	    Programs.Num() > MaxEntries || Manifest->GetNumberField(TEXT("schemaVersion")) != WireVersion)
	{
		return Fail(OutError, TEXT("Invalid game identity, Mod implementations or payload declarations."));
	}
	if (ProgramLayout.bContent && !ProgramLayout.IsPortable())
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
	int64 Remaining = MaxProgramBytes;
	for (const FProgramOutput& Program : Programs)
	{
		const int32 Size = Program.Bytes.Num();
		if (Size <= 0 || Size > Remaining)
		{
			return Fail(OutError, TEXT("Empty program file or shared program budget exceeded: ") + Program.Path);
		}
		Remaining -= Size;
		const FString Digest = HexDigest(Program.Bytes.GetData(), Size);
		if (Digest.IsEmpty())
		{
			return Fail(OutError, TEXT("Cannot hash program file: ") + Program.Path);
		}
		auto Entry = MakeShared<FJsonObject>();
		Entry->SetStringField(TEXT("executorId"), Program.ExecutorId);
		Entry->SetStringField(TEXT("path"), Program.Path);
		Entry->SetNumberField(TEXT("size"), Size);
		Entry->SetStringField(TEXT("sha256"), Digest);
		ProgramEntries.Add(MakeShared<FJsonValueObject>(Entry));
		Writer->Serialize(const_cast<uint8*>(Program.Bytes.GetData()), Size);
		++EntryCount;
	}
	return !Writer->IsError() || Fail(OutError, TEXT("Could not write the shared Mod payload."));
}

#if UMF_WITH_PORTABLE_CONTENT
bool FModArchiveWriter::AddPortableContent(const ModContent::FPortablePayload& Payload, FString& OutError)
{
	if (!Writer || Writer->IsError() || !ProgramLayout.IsPortable() || !ContentEntries.IsEmpty() ||
	    EntryCount > MaxEntries - 2 ||
	    !ProgramLayout.ContractDigest.Equals(Payload.ContractDigest, ESearchCase::CaseSensitive))
	{
		return Fail(OutError, TEXT("Expected one source and portable pair for the declared Mod content contract."));
	}
	const int64 Offset = Writer->Tell();
	const int64 Total = int64(Payload.Source.Num()) + Payload.Portable.Num();
	if (Offset < 0 || Total > MaxArchiveSize - Offset)
	{
		return Fail(OutError, TEXT("Portable content exceeds the Mod archive size limit."));
	}
	// Hash and write the same snapshots without reopening staged files.
	if (!RecordPackageSource(Payload.Source, SourcePath, ContentEntries) ||
	    !RecordPackageSource(Payload.Portable, PortablePath, ContentEntries))
	{
		return Fail(OutError, TEXT("Missing, oversized or unreadable Mod content section."));
	}
	Writer->Serialize(const_cast<uint8*>(Payload.Source.GetData()), Payload.Source.Num());
	Writer->Serialize(const_cast<uint8*>(Payload.Portable.GetData()), Payload.Portable.Num());
	EntryCount += 2;
	return !Writer->IsError() || Fail(OutError, TEXT("Could not write both Mod content sections."));
}
#endif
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
		Entries.Add(MakeShared<FJsonValueObject>(MakePayloadDescriptor(Name, Size, Digest)));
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
	if (!Writer || Writer->IsError() || ProgramLayout.bContent != !ContentEntries.IsEmpty() ||
	    (ProgramLayout.IsPortable() && ContentEntries.Num() != 2))
	{
		return Fail(OutError, TEXT("Missing declared Mod payloads or incomplete output."));
	}
	const auto Index = MakeShared<FJsonObject>();
	Index->SetStringField(TEXT("manifestSha256"), ManifestDigest);
	Index->SetArrayField(TEXT("programs"), ProgramEntries);
	if (!ContentEntries.IsEmpty())
	{
		Index->SetArrayField(TEXT("entries"), ContentEntries);
	}
	const FString IndexText = PackageJson(Index);
	const FTCHARToUTF8 Bytes(*IndexText);
	const int64 IndexOffset = Writer->Tell();
	const int64 Size = IndexOffset + Bytes.Length();
	TArray<FProgramFileDesc> Files;
	if (!ReadProgramIndex(ProgramLayout, *Index, Files) || Bytes.Length() <= 0 || Bytes.Length() > MaxIndexSize ||
	    IndexOffset < HeaderSize + ManifestSize || Size > MaxArchiveSize)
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
	// Two commandlets can select the same next version before either publishes.
	FSystemWideCriticalSection PublishLock(TEXT("UMFPackagePublish"), FTimespan::FromSeconds(10));
	if (Digest.IsEmpty() || !PublishLock.IsValid() || FPaths::FileExists(Destination) ||
	    !IFileManager::Get().Move(*Destination, *Partial, false, false, false, true))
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
