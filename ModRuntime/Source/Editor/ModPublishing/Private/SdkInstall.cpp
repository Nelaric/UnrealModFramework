// Copyright (c) 2026 Nelaric Contributors
/** @file SdkInstall.cpp
 * @brief Stages complete SDK releases and protects existing author files
 * during installation.
 */
#include "SdkInstall.h"

#include "HAL/FileManager.h"
#include "Misc/ScopeExit.h"
#include "PublishingFiles.h"

namespace Mod::Publishing::Sdk
{
namespace
{
/** @brief Tracks which directory renames have committed, including the gap
 * between backup and activation.
 */
struct FReplacement
{
	FString Incoming;
	FString Destination;
	FString Previous;
	bool bBackedUp = false;
	bool bInstalled = false;
};

bool Replace(FReplacement& Change, FModSdkReport& Report)
{
	if (FPaths::DirectoryExists(Change.Destination))
	{
		const FString PreviousRoot = FPaths::GetPath(Change.Previous);
		if (!IFileManager::Get().MakeDirectory(*PreviousRoot, true))
		{
			Report.Error = TEXT("Cannot create SDK backup directory: ") + PreviousRoot;
			return false;
		}
		if (!Files::Rename(Change.Destination, Change.Previous, Report.Error))
		{
			return false;
		}
		Report.BackupDirectory = PreviousRoot;
		Change.bBackedUp = true;
	}
	Change.bInstalled = Files::Rename(Change.Incoming, Change.Destination, Report.Error);
	return Change.bInstalled;
}

void Restore(TArray<FReplacement>& Changes, FModSdkReport& Report)
{
	for (int32 Index = Changes.Num() - 1; Index >= 0; --Index)
	{
		const FReplacement& Change = Changes[Index];
		FString Failure;
		if ((Change.bInstalled && !Files::Rename(Change.Destination, Change.Incoming, Failure)) ||
		    (Change.bBackedUp && !Files::Rename(Change.Previous, Change.Destination, Failure)))
		{
			Report.Error += TEXT("\nRollback failed: ") + Failure;
		}
	}
}

bool CanReplace(const FString& Destination, const FModSdkRelease& Release, FString& Error)
{
	if (!FPaths::DirectoryExists(Destination))
	{
		return true;
	}
	// Only replace a recognized SDK for the same game. Ordinary project plugins belong to the author.
	FBundle Existing;
	if (!ReadBundle(Destination, Existing, Error) || Existing.Release.PluginName != Release.PluginName ||
	    Existing.Release.GameId != Release.GameId)
	{
		Error = TEXT("Cannot replace an unrelated project plugin: ") + Destination;
		return false;
	}
	return true;
}
} // namespace

bool PublishBundle(const FBundle& Bundle, const FString& Destination, FString& Error)
{
	if (FPaths::DirectoryExists(Destination) || FPaths::FileExists(Destination))
	{
		Error = TEXT("SDK versions are immutable. The release already exists: ") + Destination;
		return false;
	}
	const FString Staging = Destination + TEXT(".incoming-") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
	ON_SCOPE_EXIT
	{
		IFileManager::Get().DeleteDirectory(*Staging, false, true);
	};
	return Stage(Bundle, Staging, Error) && Files::Rename(Staging, Destination, Error);
}

bool Install(const FString& Root, const FString& LockPath, const TArray<FBundle>& Bundles, FModSdkReport& Report)
{
	const FString Work = Root / TEXT("Saved/ModPublishing/SDK") / FGuid::NewGuid().ToString(EGuidFormats::Digits);
	const FString Staging = Work / TEXT("Incoming");
	const FString Plugins = Root / TEXT("Plugins");
	ON_SCOPE_EXIT
	{
		// Previous directories may contain local changes. Never remove them, including after a rollback failure.
		IFileManager::Get().DeleteDirectory(*Staging, false, true);
	};
	TArray<FReplacement> Changes;
	for (const FBundle& Bundle : Bundles)
	{
		const FString& Name = Bundle.Release.PluginName;
		FReplacement& Change = Changes.AddDefaulted_GetRef();
		Change.Incoming = Staging / Name;
		Change.Destination = Plugins / Name;
		Change.Previous = Work / TEXT("Previous") / Name;
		if (!CanReplace(Change.Destination, Bundle.Release, Report.Error) ||
		    !Stage(Bundle, Change.Incoming, Report.Error))
		{
			return false;
		}
	}
	if (!IFileManager::Get().MakeDirectory(*Plugins, true))
	{
		Report.Error = TEXT("Cannot create project plugin directory: ") + Plugins;
		return false;
	}
	for (FReplacement& Change : Changes)
	{
		if (!Replace(Change, Report))
		{
			Restore(Changes, Report);
			return false;
		}
	}
	if (!Files::Write(LockPath, Report.Release, Report.Error))
	{
		Restore(Changes, Report);
		return false;
	}
	return true;
}
} // namespace Mod::Publishing::Sdk
