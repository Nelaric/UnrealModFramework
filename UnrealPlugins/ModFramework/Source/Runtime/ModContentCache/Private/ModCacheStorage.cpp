// Copyright (c) 2026 Nelaric Contributors
/** @file ModCacheStorage.cpp
 * @brief Commits derived files atomically outside virtual mounts.
 */
#include "ModCacheStorage.h"

#include "HAL/PlatformProcess.h"
#include "HAL/PlatformProperties.h"
#include "Misc/App.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"

#if PLATFORM_WINDOWS
#include "Windows/WindowsHWrapper.h"
#else
#include <cerrno>
#include <cstdio>
#include <sys/stat.h>
#endif

namespace ModContent::CacheStorage
{
namespace
{
/// Invalid entries include links, device nodes and inaccessible paths.
enum class EPathKind : uint8
{
	Missing,
	Directory,
	File,
	Invalid
};

EPathKind InspectPath(const FString& Path)
{
#if PLATFORM_WINDOWS
	const uint32 Flags = ::GetFileAttributesW(*Path);
	if (Flags == INVALID_FILE_ATTRIBUTES)
	{
		const uint32 Code = ::GetLastError();
		return Code == ERROR_FILE_NOT_FOUND || Code == ERROR_PATH_NOT_FOUND ? EPathKind::Missing : EPathKind::Invalid;
	}
	if (Flags & (FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_DEVICE))
	{
		return EPathKind::Invalid;
	}
	return Flags & FILE_ATTRIBUTE_DIRECTORY ? EPathKind::Directory : EPathKind::File;
#else
	// IsSymlink is optional on UE's mobile file layers. lstat also rejects device nodes and FIFOs.
	struct stat Status = {};
	if (::lstat(TCHAR_TO_UTF8(*Path), &Status) != 0)
	{
		return errno == ENOENT ? EPathKind::Missing : EPathKind::Invalid;
	}
	if (S_ISDIR(Status.st_mode))
	{
		return EPathKind::Directory;
	}
	return S_ISREG(Status.st_mode) && Status.st_nlink == 1 ? EPathKind::File : EPathKind::Invalid;
#endif
}

FString LocalSavedPath()
{
#if PLATFORM_MAC
	if (FPlatformProperties::RequiresCookedData())
	{
		return FPaths::Combine(FPlatformProcess::UserSettingsDir(), FApp::GetProjectName());
	}
#endif
#if PLATFORM_IOS || PLATFORM_ANDROID
	// Resolve the writable sandbox before using native path metadata or renaming directories.
	return IPlatformFile::GetPlatformPhysical().ConvertToAbsolutePathForExternalAppForWrite(*FPaths::ProjectSavedDir());
#else
	return FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir());
#endif
}

bool Rename(const FString& From, const FString& To, bool bReplace)
{
#if PLATFORM_WINDOWS
	// Plain IPlatformFile::MoveFile cannot replace an existing record on Windows.
	return !!::MoveFileExW(*From, *To,
	                       bReplace ? MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH : MOVEFILE_WRITE_THROUGH);
#else
	// iOS MoveFile probes for a regular source file and cannot move a directory.
	return (bReplace || InspectPath(To) == EPathKind::Missing) &&
	       std::rename(TCHAR_TO_UTF8(*From), TCHAR_TO_UTF8(*To)) == 0;
#endif
}

void DeleteOwnedFile(const FString& Path)
{
	if (InspectPath(Path) == EPathKind::File)
	{
		IPlatformFile::GetPlatformPhysical().DeleteFile(*Path);
	}
}
} // namespace

FString Directory(const TCHAR* Layer, bool bCreate)
{
	FString Path = LocalSavedPath();
	if (Path.IsEmpty() || FPaths::IsRelative(Path))
	{
		return {};
	}
	IPlatformFile& Files = IPlatformFile::GetPlatformPhysical();
	if (bCreate && !Files.DirectoryExists(*Path) && !Files.CreateDirectoryTree(*Path))
	{
		return {};
	}
	// Saved is the application's trusted anchor. Check every child before descending into it.
	for (const TCHAR* Part : {TEXT("Mods"), TEXT("DerivedData"), Layer})
	{
		Path /= Part;
		EPathKind Kind = InspectPath(Path);
		if (Kind == EPathKind::Missing && bCreate)
		{
			Files.CreateDirectory(*Path);
			Kind = InspectPath(Path);
		}
		if (Kind != EPathKind::Directory)
		{
			return {};
		}
	}
	return Path;
}

TUniquePtr<IFileHandle> OpenFile(const FString& Path)
{
	return TUniquePtr<IFileHandle>(
	    InspectPath(Path) == EPathKind::File ? IPlatformFile::GetPlatformPhysical().OpenRead(*Path) : nullptr);
}

TUniquePtr<IFileHandle> CreateFileHandle(const FString& Path)
{
	return TUniquePtr<IFileHandle>(
	    InspectPath(Path) == EPathKind::Missing ? IPlatformFile::GetPlatformPhysical().OpenWrite(*Path) : nullptr);
}

bool PublishRecord(const FString& Path, TConstArrayView<uint8> Header, TConstArrayView<uint8> Payload)
{
	const FString Parent = FPaths::GetPath(Path);
	const EPathKind Kind = InspectPath(Path);
	if ((Kind != EPathKind::Missing && Kind != EPathKind::File) || InspectPath(Parent) != EPathKind::Directory)
	{
		return false;
	}
	const FString Temp = Parent / (FGuid::NewGuid().ToString(EGuidFormats::DigitsLower) + TEXT(".tmp"));
	TUniquePtr<IFileHandle> File = CreateFileHandle(Temp);
	if (!File)
	{
		return false;
	}
	const bool bSaved = File->Write(Header.GetData(), Header.Num()) &&
	                    (Payload.IsEmpty() || File->Write(Payload.GetData(), Payload.Num())) && File->Flush(true);
	File.Reset();
	if (bSaved && Rename(Temp, Path, true))
	{
		return true;
	}
	DeleteOwnedFile(Temp);
	return false;
}

FString CreateStage(const FString& Generation)
{
	const FString Parent = Directory(TEXT("Staging"), true);
	if (Parent.IsEmpty())
	{
		return {};
	}
	const FString Stage = Parent / Generation;
	if (InspectPath(Stage) != EPathKind::Missing || !IPlatformFile::GetPlatformPhysical().CreateDirectory(*Stage) ||
	    InspectPath(Stage) != EPathKind::Directory)
	{
		return {};
	}
	return Stage;
}

void DiscardGeneration(const FString& Stage, TConstArrayView<FString> Names)
{
	if (InspectPath(Stage) == EPathKind::Directory)
	{
		// Never recurse through a tree that could have been changed between creation and cleanup.
		for (const FString& Name : Names)
		{
			DeleteOwnedFile(Stage / Name);
		}
		IPlatformFile::GetPlatformPhysical().DeleteDirectory(*Stage);
	}
}

bool PublishStage(const FString& Stage, const FString& Destination)
{
	return InspectPath(Stage) == EPathKind::Directory && InspectPath(Destination) == EPathKind::Missing &&
	       Rename(Stage, Destination, false);
}

bool CheckInventory(const FString& Root, TConstArrayView<FString> Names)
{
	if (InspectPath(Root) != EPathKind::Directory)
	{
		return false;
	}
	TSet<FString> Pending;
	for (const FString& Name : Names)
	{
		Pending.Add(Name);
	}
	bool bValid = true;
	const bool bEnumerated = IPlatformFile::GetPlatformPhysical().IterateDirectory(
	    *Root,
	    [&](const TCHAR* Item, bool bDirectory)
	    {
		    bValid = bValid && !bDirectory && Pending.Remove(FPaths::GetCleanFilename(Item)) == 1 &&
		             InspectPath(Item) == EPathKind::File;
		    return bValid;
	    });
	return bEnumerated && bValid && Pending.IsEmpty();
}
} // namespace ModContent::CacheStorage
