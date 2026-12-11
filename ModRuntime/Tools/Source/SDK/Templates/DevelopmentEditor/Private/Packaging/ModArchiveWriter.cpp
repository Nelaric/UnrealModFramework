// Copyright (c) 2026 Nelaric Contributors
#include "ModArchiveWriter.h"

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
constexpr int64 HeaderSize = 64;
constexpr int64 MaxPackageSize = 64ll * 1024 * 1024 * 1024;
constexpr int64 MaxIndexSize = 64ll * 1024 * 1024;
constexpr int64 MaxManifestSize = 1024 * 1024;
constexpr int64 MaxNativeSize = 64ll * 1024 * 1024;
constexpr int32 MaxFiles = 65536;
constexpr int64 ChunkSize = 1024 * 1024;
constexpr int32 WindowsTargetCount = 4;

#define MOD_SUFFIX_Pe TEXT(".dll")
#define MOD_SUFFIX_Elf TEXT(".so")
#define MOD_SUFFIX_MachO TEXT(".dylib")
#define MOD_TARGET(Platform, Arch, Cook, Format) {TEXT(#Platform), TEXT(#Arch), TEXT(#Cook), MOD_SUFFIX_##Format},
const FModCookTarget Targets[] = {
#include "ModPackageTargets.inl"
};
#undef MOD_TARGET
#undef MOD_SUFFIX_MachO
#undef MOD_SUFFIX_Elf
#undef MOD_SUFFIX_Pe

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
	if (!Input || Size < 0 || Size > MaxPackageSize || Input->TotalSize() != Size)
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

bool ToEntryPath(const FString& Stage, const FString& File, const FString& Prefix, FString& OutPath)
{
	OutPath = File;
	FPaths::NormalizeFilename(OutPath);
	if (!FPaths::MakePathRelativeTo(OutPath, *(Stage + TEXT("/"))) ||
	    !OutPath.StartsWith(Prefix, ESearchCase::CaseSensitive) || OutPath.Contains(TEXT("..")) ||
	    OutPath.Contains(TEXT(":")) || FTCHARToUTF8(*OutPath).Length() > 512)
	{
		return false;
	}
	FString App, Contents;
	if (OutPath.Split(TEXT(".app/Contents/UE/"), &App, &Contents))
	{
		OutPath = Prefix + Contents;
	}
	OutPath = TEXT("Content/") + OutPath;
	return true;
}
} // namespace

TArrayView<const FModCookTarget> GetModCookTargets()
{
	static_assert(UE_ARRAY_COUNT(Targets) == 6);
#if PLATFORM_WINDOWS
	return MakeArrayView(Targets, WindowsTargetCount);
#elif PLATFORM_MAC
	return MakeArrayView(Targets + WindowsTargetCount, UE_ARRAY_COUNT(Targets) - WindowsTargetCount);
#else
	return {};
#endif
}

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
	if (Digest.IsEmpty() || OutFiles.Num() == MaxFiles)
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

bool FModArchiveWriter::Begin(const TSharedRef<FJsonObject>& Manifest, FString& OutError)
{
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
	return !Writer->IsError() || Fail(OutError, TEXT("Could not write the Mod manifest."));
}

bool FModArchiveWriter::AddTarget(const FModCookTarget& Target, const TSharedRef<FJsonObject>& Release,
                                  const FString& Stage, const FString& ProjectName, const FString& NativeLibrary,
                                  FString& OutError)
{
	const FString Prefix = FString(Target.CookPlatform) + TEXT("/");
	const FString Backend = Release->GetStringField(TEXT("backend"));
	const bool bIoStore = Backend == TEXT("IoStore");
	const bool bHasContent = !Stage.IsEmpty();
	const FString ModRoot = TEXT("/") + ProjectName + TEXT("/Content/");
	TArray<FString> Files;
	if (bHasContent)
	{
		IFileManager::Get().FindFilesRecursive(Files, *Stage, TEXT("*"), true, false);
	}
	Files.Sort([](const FString& Left, const FString& Right)
	           { return Left.Compare(Right, ESearchCase::CaseSensitive) < 0; });
	TArray<TSharedPtr<FJsonValue>> Entries;
	TSet<FString> Paks, Tocs, Data, Signatures, Names;
	FString ContainerRoot;
	const auto WriteEntry = [&](const FString& File, const FString& Name)
	{
		const int64 Size = IFileManager::Get().FileSize(*File);
		const int64 Offset = Writer->Tell();
		if (Size <= 0 || Offset < 0 || Size > MaxPackageSize - Offset || EntryCount == MaxFiles)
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
		FPaths::MakePathRelativeTo(Normalized, *(Stage + TEXT("/")));
		const int32 Marker = Normalized.Find(ModRoot, ESearchCase::IgnoreCase);
		if (Marker == INDEX_NONE)
		{
			continue;
		}
		const FString Type = FPaths::GetExtension(Normalized).ToLower();
		if (Type != TEXT("pak") && Type != TEXT("utoc") && Type != TEXT("ucas") && Type != TEXT("sig"))
		{
			continue;
		}
		FString Name;
		const FString Root = Normalized.Left(Marker).ToLower();
		if (!ToEntryPath(Stage, File, Prefix, Name) || Names.Contains(Name.ToLower()) ||
		    (!ContainerRoot.IsEmpty() && ContainerRoot != Root))
		{
			return Fail(OutError, TEXT("Unexpected staged Mod container ") + File);
		}
		Names.Add(Name.ToLower());
		ContainerRoot = Root;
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
	if (bHasContent && (Paks.IsEmpty() || Paks.Num() > 128 || bIoStore != !Tocs.IsEmpty() || Data.Num() != Tocs.Num() ||
	                    !Paks.Includes(Tocs) || !Paks.Includes(Signatures) || !Tocs.Includes(Data)))
	{
		return Fail(OutError, TEXT("Cook did not stage a complete set of containers for the Mod."));
	}
	if (!NativeLibrary.IsEmpty() &&
	    (IFileManager::Get().FileSize(*NativeLibrary) > MaxNativeSize ||
	     !WriteEntry(NativeLibrary, FString(TEXT("Native/Extension")) + Target.NativeSuffix)))
	{
		return Fail(OutError, TEXT("Could not include the target's native library."));
	}
	if (Entries.IsEmpty())
	{
		return Fail(OutError, TEXT("The target has no Mod payload."));
	}

	const auto Profile = MakeShared<FJsonObject>();
	Profile->SetObjectField(TEXT("release"), Release);
	Profile->SetStringField(TEXT("manifestSha256"), ManifestDigest);
	const FString Text = PackageJson(Profile);
	const auto Group = MakeShared<FJsonObject>();
	Group->SetStringField(TEXT("profile"), Text);
	Group->SetStringField(TEXT("cookProfileId"), DigestText(Text));
	Group->SetArrayField(TEXT("entries"), MoveTemp(Entries));
	Groups.Add(MakeShared<FJsonValueObject>(Group));
	return true;
}

bool FModArchiveWriter::Commit(TSharedRef<FJsonObject> Result, FString& OutError)
{
	const auto Index = MakeShared<FJsonObject>();
	Index->SetArrayField(TEXT("targets"), Groups);
	const FString IndexText = PackageJson(Index);
	const FTCHARToUTF8 Bytes(*IndexText);
	const int64 IndexOffset = Writer->Tell();
	const int64 Size = IndexOffset + Bytes.Length();
	if (Groups.Num() != GetModCookTargets().Num() || Bytes.Length() > MaxIndexSize || Size > MaxPackageSize)
	{
		return Fail(OutError, TEXT("The Mod archive is incomplete or exceeds the package limits."));
	}
	WriteBytes(*Writer, Bytes);
	Writer->Seek(0);
	uint8 Magic[8] = {'U', 'M', 'F', 'M', 'O', 'D', 0, 0};
	uint16 Version = 0;
	uint16 Flags = 0;
	uint32 HeaderBytes = HeaderSize;
	uint64 ManifestOffset = HeaderSize;
	uint64 ManifestBytes = ManifestSize;
	uint64 IndexPosition = IndexOffset;
	uint64 IndexBytes = Bytes.Length();
	uint64 ArchiveBytes = Size;
	uint64 Kind = PLATFORM_MAC ? 1 : 2;
	Writer->Serialize(Magic, sizeof(Magic));
	*Writer << Version << Flags << HeaderBytes << ManifestOffset << ManifestBytes << IndexPosition << IndexBytes
	        << ArchiveBytes << Kind;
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
