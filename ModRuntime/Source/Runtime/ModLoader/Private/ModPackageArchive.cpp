// Copyright (c) 2026 Nelaric Contributors
/** @file ModPackageArchive.cpp
 * @brief Shares read-only archive inspection with the loader and prepares
 * physical host payloads for mounting.
 */
#include "ModPackageArchive.h"

#include "ModArchiveInspection.h"
#include "ModArchiveReader.h"

#include "Algo/AllOf.h"
#include "Containers/StringConv.h"
#include "GenericPlatform/GenericPlatformFile.h"
#include "HAL/PlatformProcess.h"
#include "HAL/PlatformProperties.h"
#include "Misc/App.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "Templates/Function.h"

THIRD_PARTY_INCLUDES_START
#include <openssl/sha.h>
THIRD_PARTY_INCLUDES_END

namespace Mod::Loader::Private
{
namespace
{
using Archive::FArchiveContents;
using Archive::FEntry;
using Archive::IsDigest;
using Archive::IsIdentifier;
constexpr int32 MaxTrustedDigests = 4096;
constexpr int32 ChunkSize = 1024 * 1024;

/// Incremental hashing for legacy archives and the separate gameplay plan API.
class FSha256
{
public:
	FSha256()
	{
		bValid = SHA256_Init(&Context) == 1;
	}

	bool Update(const uint8* Data, uint64 Size)
	{
		bValid = bValid && SHA256_Update(&Context, Data, static_cast<SIZE_T>(Size)) == 1;
		return bValid;
	}

	FString Finish()
	{
		uint8 Digest[SHA256_DIGEST_LENGTH];
		return bValid && SHA256_Final(Digest, &Context) == 1 ? BytesToHex(Digest, sizeof(Digest)).ToLower() : FString();
	}

private:
	SHA256_CTX Context;
	bool bValid = false;
};

// Use the mobile platform file sandbox and keep writable macOS files outside the signed app bundle.
FString StorageDirectory(bool bCache)
{
#if PLATFORM_IOS || PLATFORM_ANDROID
	return FPaths::ProjectSavedDir();
#else
#if PLATFORM_MAC
	if (FPlatformProperties::RequiresCookedData())
	{
		return FPaths::Combine(FPlatformProcess::UserSettingsDir(), FApp::GetProjectName());
	}
#endif
	if (bCache)
	{
		return FPaths::ProjectSavedDir();
	}
	return FPlatformProperties::RequiresCookedData()
	           ? FPaths::GetPath(FPlatformProcess::ExecutablePath())
	           : FPaths::Combine(FPaths::ProjectDir(), TEXT("Binaries"), FPlatformProcess::GetBinariesSubdirectory());
#endif
}

bool IsLink(IPlatformFile& Files, const FString& Path)
{
	return Files.IsSymlink(*Path) == ESymlinkResult::Symlink;
}

bool ReadChunks(IFileHandle& Input, uint64 Size, FPreparationBudget Budget,
                TFunctionRef<bool(const uint8*, int64)> Consume)
{
	TArray<uint8> Buffer;
	Buffer.SetNumUninitialized(static_cast<int32>(FMath::Min<uint64>(Size, ChunkSize)));
	while (Size > 0)
	{
		const int64 Count = static_cast<int64>(FMath::Min<uint64>(Size, Buffer.Num()));
		if (Budget.IsExpired() || !Input.Read(Buffer.GetData(), Count) || !Consume(Buffer.GetData(), Count))
		{
			return false;
		}
		Size -= Count;
	}
	return true;
}

bool FailTransfer(FLoadResult& Result, FPreparationBudget Budget, ELoadError Error, FString Detail)
{
	return Budget.IsExpired() ? Fail(Result, ELoadError::TimedOut, TEXT("Mod package preparation timed out."))
	                          : Fail(Result, Error, MoveTemp(Detail));
}

bool MatchesDigest(IFileHandle& File, uint64 Size, const FString& Digest, FPreparationBudget Budget)
{
	FSha256 Hash;
	return ReadChunks(File, Size, Budget,
	                  [&Hash](const uint8* Data, int64 Count) { return Hash.Update(Data, Count); }) &&
	       Hash.Finish().Equals(Digest, ESearchCase::IgnoreCase);
}

bool MatchesSource(IFileHandle& Source, uint64 Offset, IFileHandle& File, uint64 Size, FPreparationBudget Budget)
{
	if (!Source.Seek(static_cast<int64>(Offset)))
	{
		return false;
	}
	TArray<uint8> Buffer;
	Buffer.SetNumUninitialized(static_cast<int32>(FMath::Min<uint64>(Size, ChunkSize)));
	return ReadChunks(
	    File, Size, Budget, [&Source, &Buffer](const uint8* Data, int64 Count)
	    { return Source.Read(Buffer.GetData(), Count) && FMemory::Memcmp(Buffer.GetData(), Data, Count) == 0; });
}

bool HashLegacyArchive(IFileHandle& Input, const Archive::FArchiveBytes& Bytes, const FArchiveContents& Contents,
                       FPreparationBudget Budget, FLoadResult& Result)
{
	const auto& Entries = Contents.Entries;
	// The selected entries form a contiguous run. Check their digests in the same pass as
	// the legacy archive digest and use the exact metadata that the reader just validated.
	FSha256 Whole;
	const auto Update = [&Whole](const uint8* Data, int64 Count) { return Whole.Update(Data, Count); };
	const uint64 Start = static_cast<uint64>(Bytes.Header.Num()) + Bytes.Manifest.Num();
	if (!Update(Bytes.Header.GetData(), Bytes.Header.Num()) ||
	    !Update(Bytes.Manifest.GetData(), Bytes.Manifest.Num()) || !Input.Seek(static_cast<int64>(Start)) ||
	    !ReadChunks(Input, Entries[0].Offset - Start, Budget, Update))
	{
		return FailTransfer(Result, Budget, ELoadError::IntegrityFailure, TEXT("Could not read the legacy payload."));
	}
	for (const FEntry& Entry : Entries)
	{
		FSha256 Payload;
		if (!ReadChunks(Input, Entry.Size, Budget, [&Whole, &Payload](const uint8* Data, int64 Count)
		                { return Whole.Update(Data, Count) && Payload.Update(Data, Count); }) ||
		    !Payload.Finish().Equals(Entry.Digest, ESearchCase::IgnoreCase))
		{
			return FailTransfer(Result, Budget, ELoadError::IntegrityFailure,
			                    FString::Printf(TEXT("Invalid payload for %s/%s. Entry: %s"),
			                                    Archive::Targets[Contents.TargetIndex].Platform,
			                                    Archive::Targets[Contents.TargetIndex].Architecture, *Entry.Path));
		}
	}
	const uint64 End = Entries.Last().Offset + Entries.Last().Size;
	if (!ReadChunks(Input, Bytes.IndexOffset - End, Budget, Update) ||
	    !Update(Bytes.Index.GetData(), Bytes.Index.Num()))
	{
		return FailTransfer(Result, Budget, ELoadError::IntegrityFailure,
		                    TEXT("Could not finish reading the legacy archive."));
	}
	Result.Package.ArchiveSha256 = Whole.Finish();
	return !Result.Package.ArchiveSha256.IsEmpty() ||
	       Fail(Result, ELoadError::IntegrityFailure, TEXT("Could not compute the legacy archive digest."));
}

bool ReadCandidate(FPreparationBudget Budget, FLoadResult& Result, TUniquePtr<IFileHandle>& Input,
                   FArchiveContents& Selected)
{
	IPlatformFile& Files = IPlatformFile::GetPlatformPhysical();
	if (!Result.Path.IsEmpty() && !IsLink(Files, Result.Path))
	{
		Input.Reset(Files.OpenRead(*Result.Path));
	}
	if (!Input)
	{
		return Fail(Result, ELoadError::InputUnavailable, TEXT("Could not open the physical Mod archive for reading."));
	}
	Archive::FArchiveBytes Bytes;
	if (!Archive::ReadArchive(*Input, Budget, Result, Selected, Bytes))
	{
		return false;
	}
	if (Budget.IsExpired())
	{
		return Fail(Result, ELoadError::TimedOut, TEXT("Mod archive inspection timed out."));
	}
	// v6 admission and identity depend exclusively on the validated metadata.
	return Result.Package.Guid.IsValid() || HashLegacyArchive(*Input, Bytes, Selected, Budget, Result);
}

void ResolvePaths(const FString& Root, FArchiveContents& Contents, FLoadResult& Result)
{
	const auto& Target = Archive::Targets[Contents.TargetIndex];
	Contents.Prepared.StageRoot = FPaths::Combine(Root, TEXT("Content"), Target.CookPlatform);
	for (FNativeContainer& Container : Contents.Prepared.Containers)
	{
		Container.PakPath = Root / Container.PakPath;
		if (!Container.TocPath.IsEmpty())
		{
			Container.TocPath = Root / Container.TocPath;
		}
	}
	if (Contents.NativeIndex != INDEX_NONE)
	{
		const FEntry& Entry = Contents.Entries[Contents.NativeIndex];
		auto Code = MakeShared<FNativeCode, ESPMode::ThreadSafe>();
		Code->Path = Root / Entry.Path;
		Code->Digest = Entry.Digest;
		Code->SourceArchive = Result.Path;
		Code->Offset = Entry.Offset;
		Code->Size = Entry.Size;
		Code->Target = Target.NativeTarget();
		Result.Package.NativeCode = MoveTemp(Code);
	}
}

bool VerifyCache(IPlatformFile& Files, IFileHandle& Source, const FString& Directory, const TArray<FEntry>& Entries,
                 FPreparationBudget Budget)
{
	if (IsLink(Files, Directory))
	{
		return false;
	}
	TSet<FString> Expected;
	for (const FEntry& Entry : Entries)
	{
		Expected.Add(FPaths::Combine(Directory, Entry.Path));
	}
	int32 Visited = 0;
	if (!Files.IterateDirectoryRecursively(*Directory,
	                                       [&Files, &Expected, &Visited, Budget](const TCHAR* Path, bool bIsDirectory)
	                                       {
		                                       FString Normalized(Path);
		                                       FPaths::NormalizeFilename(Normalized);
		                                       return !Budget.IsExpired() && ++Visited <= Archive::MaxEntries * 16 &&
		                                              !IsLink(Files, Normalized) &&
		                                              (bIsDirectory || Expected.Remove(Normalized) == 1);
	                                       }) ||
	    !Expected.IsEmpty())
	{
		return false;
	}
	for (const FEntry& Entry : Entries)
	{
		const FString Path = FPaths::Combine(Directory, Entry.Path);
		TUniquePtr<IFileHandle> File(Files.OpenRead(*Path));
		if (!File || File->Size() != static_cast<int64>(Entry.Size))
		{
			return false;
		}
		// GUID and version can stay the same across a reinstall. Reuse v6 files only when
		// their exact bytes still match this handle's selected target.
		const bool bMatches = Entry.Digest.IsEmpty() ? MatchesSource(Source, Entry.Offset, *File, Entry.Size, Budget)
		                                             : MatchesDigest(*File, Entry.Size, Entry.Digest, Budget);
		if (!bMatches)
		{
			return false;
		}
	}
	return true;
}

bool ExtractEntry(IFileHandle& Input, const FString& Pending, const FEntry& Entry, FPreparationBudget Budget,
                  FLoadResult& Result)
{
	IPlatformFile& Files = IPlatformFile::GetPlatformPhysical();
	const FString Path = FPaths::Combine(Pending, Entry.Path);
	if (!Files.CreateDirectoryTree(*FPaths::GetPath(Path)) || IsLink(Files, Path) ||
	    !Input.Seek(static_cast<int64>(Entry.Offset)))
	{
		return Fail(Result, ELoadError::CacheFailure, TEXT("Could not prepare the payload path ") + Entry.Path);
	}
	TUniquePtr<IFileHandle> Output(Files.OpenWrite(*Path, false, false));
	TOptional<FSha256> LegacyHash;
	if (!Entry.Digest.IsEmpty())
	{
		// The source could have changed since v5 admission. Verify the bytes actually written.
		LegacyHash.Emplace();
	}
	const auto Write = [&Output, &LegacyHash](const uint8* Data, int64 Count)
	{ return (!LegacyHash || LegacyHash->Update(Data, Count)) && Output->Write(Data, Count); };
	if (!Output || !ReadChunks(Input, Entry.Size, Budget, Write) || Output->Tell() != static_cast<int64>(Entry.Size) ||
	    !Output->Flush())
	{
		return FailTransfer(Result, Budget, ELoadError::CacheFailure, TEXT("Could not extract ") + Entry.Path);
	}
	if (LegacyHash && !LegacyHash->Finish().Equals(Entry.Digest, ESearchCase::IgnoreCase))
	{
		return Fail(Result, ELoadError::IntegrityFailure, TEXT("Invalid legacy payload for ") + Entry.Path);
	}
	return true;
}

FString CacheName(const FMountedPackage& Package, const Archive::FTargetSpec& Target)
{
	if (Package.Guid.IsValid())
	{
		return Package.ModId + TEXT("-") + Package.Version + TEXT("-") + Target.Architecture + TEXT("-") +
		       Target.CookPlatform;
	}
	return Package.ArchiveSha256 + TEXT("-") + Native::GetHostArchitecture() + TEXT("-") +
	       ANSI_TO_TCHAR(FPlatformProperties::IniPlatformName());
}

bool PrepareCache(IFileHandle& Input, const FArchiveContents& Contents, FPreparationBudget Budget, FLoadResult& Result,
                  FString& OutCacheDirectory)
{
	IPlatformFile& Files = IPlatformFile::GetPlatformPhysical();
	const FString Root = FPaths::ConvertRelativePathToFull(FPaths::Combine(StorageDirectory(true), TEXT("ModCache")));
	if (!Files.CreateDirectoryTree(*Root) || !Files.DirectoryExists(*Root) || IsLink(Files, Root))
	{
		return Fail(Result, ELoadError::CacheFailure, TEXT("The mod cache root could not be prepared."));
	}

	// Never replace a directory that another mount or preparation might still be using.
	// Additional slots are needed only when the same v6 release has different payload bytes.
	const TArray<FEntry>& Entries = Contents.Entries;
	const FString Base = Root / CacheName(Result.Package, Archive::Targets[Contents.TargetIndex]);
	OutCacheDirectory = Base;
	int32 Slot = 0;
	while (Files.DirectoryExists(*OutCacheDirectory) || IsLink(Files, OutCacheDirectory))
	{
		if (VerifyCache(Files, Input, OutCacheDirectory, Entries, Budget))
		{
			return true;
		}
		if (Budget.IsExpired() || !Result.Package.Guid.IsValid())
		{
			return FailTransfer(Result, Budget, ELoadError::CacheFailure,
			                    TEXT("The existing mod cache differs from the verified archive."));
		}
		OutCacheDirectory = Base + TEXT("-") + FString::FromInt(++Slot);
	}
	const FString Pending = FPaths::Combine(Root, TEXT(".pending-") + FGuid::NewGuid().ToString(EGuidFormats::Digits));
	if (Files.DirectoryExists(*Pending) || IsLink(Files, Pending) || !Files.CreateDirectory(*Pending))
	{
		return Fail(Result, ELoadError::CacheFailure, TEXT("The temporary mod cache could not be created."));
	}
	ON_SCOPE_EXIT
	{
		// OWNERSHIP: Clean up the unpublished directory owned by this call.
		if (Files.DirectoryExists(*Pending) && !IsLink(Files, Pending))
		{
			Files.DeleteDirectoryRecursively(*Pending);
		}
	};
	for (const FEntry& Entry : Entries)
	{
		if (!ExtractEntry(Input, Pending, Entry, Budget, Result))
		{
			return false;
		}
	}
	// A concurrent publisher may have won the directory name. Only accept its complete,
	// independently verified target, even if both packages carry the same GUID and version.
	if (!Files.MoveFile(*OutCacheDirectory, *Pending) && !VerifyCache(Files, Input, OutCacheDirectory, Entries, Budget))
	{
		return FailTransfer(Result, Budget, ELoadError::CacheFailure,
		                    TEXT("The prepared cache directory could not be committed."));
	}
	return true;
}

bool ShouldEnforcePackageAllowlist(const FLoadPolicy& Policy)
{
	return Policy.bEnforcePackageAllowlist.Get(!Policy.TrustedPackageSha256.IsEmpty());
}
} // namespace

bool Fail(FLoadResult& Result, ELoadError Error, FString Detail)
{
	Result.Error = Error;
	Result.Detail = MoveTemp(Detail);
	return false;
}

bool ValidatePolicy(const FLoadPolicy& Policy, FLoadResult& Result)
{
	if (!FMath::IsFinite(Policy.PreparationTimeoutSeconds) || Policy.PreparationTimeoutSeconds < 1.0 ||
	    Policy.PreparationTimeoutSeconds > 3600.0)
	{
		return Fail(Result, ELoadError::InvalidPolicy,
		            TEXT("The preparation timeout must be between 1 and 3600 seconds."));
	}
	if (Policy.Selection.Archives.Num() > 128 || (Policy.Selection.Enabled && Policy.Selection.Enabled->Num() > 128) ||
	    Policy.Selection.Required.Num() > 128)
	{
		return Fail(Result, ELoadError::InvalidPolicy, TEXT("The package selection exceeds the configured limit."));
	}
	for (const auto& [Id, Digest] : Policy.Selection.Archives)
	{
		if (!IsIdentifier(Id) || Id != Id.ToLower() || !IsDigest(Digest))
		{
			return Fail(Result, ELoadError::InvalidPolicy, TEXT("A package pin has an invalid Mod ID or digest."));
		}
	}
	if (Policy.GameplayReleases.Num() > MaxTrustedDigests)
	{
		return Fail(Result, ELoadError::InvalidPolicy, TEXT("The gameplay release catalog is too large."));
	}
	for (const auto& [Digest, Release] : Policy.GameplayReleases)
	{
		if (Digest != Digest.ToLower() || !IsDigest(Digest) || !IsIdentifier(Release.ReleaseId) ||
		    !IsDigest(Release.CompatibilityDigest))
		{
			return Fail(Result, ELoadError::InvalidPolicy, TEXT("The gameplay release catalog has an invalid entry."));
		}
	}
	if (ShouldEnforcePackageAllowlist(Policy) &&
	    (Policy.TrustedPackageSha256.Num() > MaxTrustedDigests ||
	     !Algo::AllOf(Policy.TrustedPackageSha256, [](const FString& Value) { return IsDigest(Value); })))
	{
		return Fail(Result, ELoadError::InvalidPolicy,
		            TEXT("TrustedPackageSha256 exceeds the digest limit or contains an invalid SHA-256."));
	}
	return true;
}

bool IsSafeRelativePath(FStringView Path)
{
	if (Path.IsEmpty() || Path.Len() > 512 || Path[0] == '/' || Path.EndsWith(TEXT("/")) || Path.Contains(TEXT("..")) ||
	    Path.Contains(TEXT("\\")) || Path.Contains(TEXT(":")) ||
	    !Algo::AllOf(Path, [](TCHAR Char) { return Char >= 32 && Char != 127; }))
	{
		return false;
	}
	const FString String(Path);
	if (FTCHARToUTF8(*String).Length() > 512 || !FPaths::ValidatePath(String))
	{
		return false;
	}
	TArray<FString> Components;
	String.ParseIntoArray(Components, TEXT("/"), false);
	return Components.Num() <= 32 && Algo::AllOf(Components,
	                                             [](const FString& Component)
	                                             {
		                                             return !Component.IsEmpty() && !Component.EndsWith(TEXT(".")) &&
		                                                    !FChar::IsWhitespace(Component[0]) &&
		                                                    !FChar::IsWhitespace(Component[Component.Len() - 1]);
	                                             });
}

bool FPreparationBudget::IsExpired() const
{
	return (Cancellation && Cancellation->Load()) || FPlatformTime::Seconds() >= Deadline;
}

bool PrepareArchive(const FLoadPolicy& Policy, FPreparationBudget Budget, FLoadResult& Result,
                    FPreparedPackage& OutPackage, const TSet<FString>* MountedIds)
{
	if (!FPaths::GetExtension(Result.Path).Equals(TEXT("mod"), ESearchCase::IgnoreCase))
	{
		return Fail(Result, ELoadError::InputUnavailable, TEXT("Loading requires a physical .mod archive."));
	}
	TUniquePtr<IFileHandle> Input;
	FArchiveContents Selected;
	if (!ReadCandidate(Budget, Result, Input, Selected))
	{
		return false;
	}
	if (!Result.Package.Guid.IsValid() && ShouldEnforcePackageAllowlist(Policy) &&
	    !Policy.TrustedPackageSha256.ContainsByPredicate(
	        [&Result](const FString& Trusted)
	        { return Trusted.Equals(Result.Package.ArchiveSha256, ESearchCase::IgnoreCase); }))
	{
		return Fail(Result, ELoadError::Untrusted, TEXT("The package digest was not approved by this host."));
	}
	if (MountedIds && MountedIds->Contains(Result.Package.ModId))
	{
		OutPackage.bSkipped = true;
		return true;
	}
	FString Directory;
	if (!PrepareCache(*Input, Selected, Budget, Result, Directory))
	{
		return false;
	}
	ResolvePaths(Directory, Selected, Result);
	OutPackage = MoveTemp(Selected.Prepared);
	return true;
}

FString InstalledModDirectory()
{
	return FPaths::ConvertRelativePathToFull(StorageDirectory(false) / TEXT("Mods"));
}

bool VerifyNativeExtension(const FMountedPackage& Package)
{
#if PLATFORM_IOS || PLATFORM_ANDROID
	return false;
#else
	IPlatformFile& Files = IPlatformFile::GetPlatformPhysical();
	if (!Package.NativeCode || Package.NativeCode->Path.IsEmpty() || IsLink(Files, Package.NativeCode->Path))
	{
		return false;
	}
	const FNativeCode& Code = *Package.NativeCode;
	TUniquePtr<IFileHandle> File(Files.OpenRead(*Code.Path));
	if (!File || Code.Size == 0 || Code.Size > Archive::MaxNativeExtensionBytes ||
	    File->Size() != static_cast<int64>(Code.Size))
	{
		return false;
	}
	const FPreparationBudget Budget{FPlatformTime::Seconds() + 5.0};
	if (!Package.Guid.IsValid())
	{
		return IsDigest(Code.Digest) && MatchesDigest(*File, Code.Size, Code.Digest, Budget);
	}

	// Both paths may have changed since preparation. Check the executable format again
	// and compare the staged image directly against the bounded source range before loading.
	if (Code.Target.Format == Native::EImageFormat::None || Code.SourceArchive.IsEmpty() ||
	    IsLink(Files, Code.SourceArchive) || !Native::MatchesImage(Native::FImageFile(*File), Code.Target) ||
	    !File->Seek(0))
	{
		return false;
	}
	TUniquePtr<IFileHandle> Source(Files.OpenRead(*Code.SourceArchive));
	return Source && Native::FImageFile(*Source).Contains(Code.Offset, Code.Size) &&
	       MatchesSource(*Source, Code.Offset, *File, Code.Size, Budget);
#endif
}
} // namespace Mod::Loader::Private

Mod::Loader::FLoadResult Mod::Loader::InspectArchive(const FString& Path)
{
	FLoadResult Result;
	Result.Path = Path;
	TUniquePtr<IFileHandle> Input;
	Private::Archive::FArchiveContents Selected;
	const Private::FPreparationBudget Budget{FPlatformTime::Seconds() + FLoadPolicy{}.PreparationTimeoutSeconds};
	Private::ReadCandidate(Budget, Result, Input, Selected);
	return Result;
}

FString Mod::Loader::HashPackagePlan(const FString& CanonicalPlan)
{
	const FTCHARToUTF8 Bytes(*CanonicalPlan);
	Private::FSha256 Hash;
	return Hash.Update(reinterpret_cast<const uint8*>(Bytes.Get()), Bytes.Length()) ? Hash.Finish() : FString();
}
