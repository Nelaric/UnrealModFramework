// Copyright (c) 2026 Nelaric Contributors
/** @file ModArchiveWriter.cpp
 * @brief Streams UMFMOD v6 payloads and publishes their trailing index and
 * fixed header.
 */
#include "ModArchiveWriter.h"

#include "Containers/StringConv.h"
#include "Dom/JsonObject.h"
#include "HAL/FileManager.h"
#include "Misc/Paths.h"
#include "Policies/CondensedJsonPrintPolicy.h"
#include "Serialization/Archive.h"
#include "Serialization/JsonSerializer.h"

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

#define MOD_SUFFIX_Pe TEXT(".dll")
#define MOD_SUFFIX_Elf TEXT(".so")
#define MOD_SUFFIX_MachO TEXT(".dylib")
#define MOD_TARGET(Platform, Arch, Cook, Format) {TEXT(#Platform), TEXT(#Arch), TEXT(#Cook), MOD_SUFFIX_##Format},
constexpr FModCookTarget Targets[] = {
#include "ModPackageTargets.inl"
#define MOD_CONTENT_TARGET(Platform, Arch, Cook) {TEXT(#Platform), TEXT(#Arch), TEXT(#Cook), nullptr},
#include "ModContentTargets.inl"
#undef MOD_CONTENT_TARGET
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

void WriteBytes(FArchive& Archive, const FTCHARToUTF8& Bytes)
{
	Archive.Serialize(const_cast<ANSICHAR*>(Bytes.Get()), Bytes.Length());
}

bool TransferFile(const FString& Filename, int64 Size, FArchive& Destination)
{
	TUniquePtr<FArchive> Input(IFileManager::Get().CreateFileReader(*Filename));
	if (!Input || Input->TotalSize() != Size)
	{
		return false;
	}
	TArray<uint8> Buffer;
	Buffer.SetNumUninitialized(static_cast<int32>(FMath::Min(Size, ChunkSize)));
	for (int64 Remaining = Size; Remaining > 0;)
	{
		const int64 Count = FMath::Min(Remaining, ChunkSize);
		Input->Serialize(Buffer.GetData(), Count);
		if (Input->IsError())
		{
			return false;
		}
		Destination.Serialize(Buffer.GetData(), Count);
		if (Destination.IsError())
		{
			return false;
		}
		Remaining -= Count;
	}
	return true;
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

TConstArrayView<FModCookTarget> GetModCookTargets()
{
	return MakeArrayView(Targets);
}

FString PackageJson(const TSharedRef<FJsonObject>& Object)
{
	FString Text;
	FJsonSerializer::Serialize(Object, TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&Text));
	return Text;
}

FModArchiveWriter::FModArchiveWriter(const FString& OutputFile, const FString& TaskDirectory, int32 TargetCount)
    : Destination(OutputFile),
      Partial(OutputFile + TEXT(".") + FPaths::GetCleanFilename(TaskDirectory) + TEXT(".partial")),
      ExpectedTargets(TargetCount)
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
	Writer.Reset(IFileManager::Get().CreateFileWriter(*Partial, FILEWRITE_NoReplaceExisting));
	bOwnsPartial = Writer.IsValid();
	if (!Writer)
	{
		return Fail(OutError, TEXT("Could not open the temporary package."));
	}
	uint8 Header[HeaderSize]{};
	Writer->Serialize(Header, sizeof(Header));
	WriteBytes(*Writer, Bytes);
	return !Writer->IsError() || Fail(OutError, TEXT("Could not write the Mod manifest."));
}

bool FModArchiveWriter::AddTarget(const FModCookTarget& Target, const TSharedRef<FJsonObject>& Release,
                                  const FString& Stage, const FString& PluginName, const FString& NativeLibrary,
                                  FString& OutError)
{
	const FString Prefix = FString(Target.CookPlatform) + TEXT("/");
	const FString Backend = Release->GetStringField(TEXT("backend"));
	const bool bIoStore = Backend == TEXT("IoStore");
	const bool bHasContent = !Stage.IsEmpty();
	const FString ModRoot = TEXT("/Plugins/") + PluginName + TEXT("/Content/");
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
		if (!TransferFile(File, Size, *Writer))
		{
			return Fail(OutError, TEXT("Could not write the staged payload ") + File);
		}
		const auto Entry = MakeShared<FJsonObject>();
		Entry->SetStringField(TEXT("path"), Name);
		Entry->SetNumberField(TEXT("size"), Size);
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
	    (!Target.NativeSuffix || IFileManager::Get().FileSize(*NativeLibrary) > MaxNativeSize ||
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
	const auto Group = MakeShared<FJsonObject>();
	Group->SetStringField(TEXT("profile"), PackageJson(Profile));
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
	if (Groups.IsEmpty() || Groups.Num() != ExpectedTargets || IndexOffset < 0 || Bytes.Length() > MaxIndexSize ||
	    Size > MaxPackageSize)
	{
		return Fail(OutError, TEXT("The Mod archive is incomplete or exceeds the package limits."));
	}
	WriteBytes(*Writer, Bytes);
	Writer->Seek(0);
	uint8 Magic[8] = {'U', 'M', 'F', 'M', 'O', 'D', 0, 0};
	uint16 Version = WireVersion;
	uint16 Flags = 0;
	uint32 HeaderBytes = HeaderSize;
	uint64 ManifestOffset = HeaderSize;
	uint64 ManifestBytes = ManifestSize;
	uint64 IndexPosition = IndexOffset;
	uint64 IndexBytes = Bytes.Length();
	uint64 ArchiveBytes = Size;
	uint64 Kind = 0;
	Writer->Serialize(Magic, sizeof(Magic));
	*Writer << Version << Flags << HeaderBytes << ManifestOffset << ManifestBytes << IndexPosition << IndexBytes
	        << ArchiveBytes << Kind;
	if (Writer->IsError() || !Writer->Close())
	{
		return Fail(OutError, TEXT("Could not finish writing the package index."));
	}
	Writer.Reset();
	if (IFileManager::Get().FileSize(*Partial) != Size ||
	    !IFileManager::Get().Move(*Destination, *Partial, false, false, false, true))
	{
		return Fail(OutError, TEXT("Could not publish the completed Mod archive to ") + Destination);
	}
	bOwnsPartial = false;
	Result->SetStringField(TEXT("artifact"), Destination);
	Result->SetNumberField(TEXT("size"), Size);
	return true;
}
} // namespace Mod::Editor
