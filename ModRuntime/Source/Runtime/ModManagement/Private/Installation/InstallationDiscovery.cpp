// Copyright (c) 2026 Nelaric Contributors
/** @file InstallationDiscovery.cpp
 * @brief Reconciles the filesystem with the process inventory without
 * touching engine mount state.
 */
#include "InstallationDiscovery.h"

#include "Algo/BinarySearch.h"
#include "Async/Async.h"
#include "HAL/PlatformTime.h"
#include "Logging/LogMacros.h"
#include "Misc/Paths.h"

namespace Mod::Management::Private
{
namespace
{
DEFINE_LOG_CATEGORY_STATIC(LogModDiscovery, Log, All);
constexpr double SettleSeconds = 0.5;
constexpr double PollSeconds = 0.1;
constexpr double FallbackSeconds = 2.0;
constexpr double ReconcileSeconds = 15.0;
constexpr int32 InspectionAttempts = 3;

bool EarlierPath(const FString& Left, const FString& Right)
{
	return Left.Compare(Right, ESearchCase::CaseSensitive) < 0;
}

bool SameStamp(const FFileStatData& Left, const FFileStatData& Right)
{
	return Left.bIsValid && Right.bIsValid && !Right.bIsDirectory && Left.FileSize == Right.FileSize &&
	       Left.ModificationTime == Right.ModificationTime && Left.CreationTime == Right.CreationTime;
}
bool SameReceipt(const FFileStatData& Left, const FFileStatData& Right)
{
	return (!Left.bIsValid && !Right.bIsValid) || SameStamp(Left, Right);
}

FString LogField(const FString& Text)
{
	// Filenames and some loader details contain author-controlled text.
	FString Result = Text.Left(256);
	for (TCHAR& Character : Result)
	{
		const uint32 Code = static_cast<uint32>(Character);
		if (Code < 0x20 || (Code >= 0x7f && Code <= 0x9f) || (Code >= 0x2028 && Code <= 0x202e) ||
		    (Code >= 0x2066 && Code <= 0x2069))
		{
			Character = TEXT(' ');
		}
	}
	return Result;
}

FString ArchiveLabel(const FString& Path, bool bManaged)
{
	if (!bManaged)
	{
		return LogField(FPaths::GetCleanFilename(Path));
	}
	// Every managed file is called Package.mod. Only show its validated GUID and version directories.
	const FString Version = FPaths::GetPath(Path);
	const FString Guid = FPaths::GetCleanFilename(FPaths::GetPath(Version));
	return LogField(Guid / FPaths::GetCleanFilename(Version) / FPaths::GetCleanFilename(Path));
}
} // namespace

FInstallationDiscovery::FInstallationDiscovery(const FInstallationStorage& InStorage) : Storage(InStorage)
{
}

const FInstallationDiscovery::FObservation* FInstallationDiscovery::Find(const TArray<FObservation>& Observations,
                                                                         const FString& Path)
{
	const int32 Index = Algo::LowerBoundBy(Observations, Path, &FObservation::Path, EarlierPath);
	return Observations.IsValidIndex(Index) && Observations[Index].Path.Equals(Path, ESearchCase::CaseSensitive)
	           ? &Observations[Index]
	           : nullptr;
}

FInventoryChanges FInstallationDiscovery::Refresh(bool bEnablePlacement)
{
	// A new PIE session may change the placement policy. Finish any readers of the previous setting first.
	if (InFlight.IsValid())
	{
		InFlight.Wait();
		InFlight.Reset();
	}
	bInvalidated = false;
	bPlacement = bEnablePlacement;
	Watcher.Stop();
	Pending = {};
	NextRegistration = 0;
	const double Now = FPlatformTime::Seconds();
	Poll(Now);
	NextScan = Now + (Watcher.IsActive() ? ReconcileSeconds : FallbackSeconds);
	return Apply(Scan(Files, Pending, true));
}

void FInstallationDiscovery::RequestRescan()
{
	bRescanRequested.Store(true);
}

void FInstallationDiscovery::Poll(double Now)
{
	NextPoll = Now + PollSeconds;
	if (bRescanRequested.Exchange(false))
	{
		NextScan = Now;
	}
	if (!bPlacement)
	{
		return;
	}

#if !PLATFORM_ANDROID && !PLATFORM_IOS
	const IO::FDirectoryChanges Changes = Watcher.ReadChanges();
	Pending.bRescan |= Changes.bRescan;
	for (const FString& Name : Changes.Names)
	{
		if (FPaths::GetExtension(Name).Equals(TEXT("mod"), ESearchCase::IgnoreCase))
		{
			Pending.Names.Add(Name);
		}
	}
	if (Pending.Names.Num() > 256)
	{
		Pending.Names.Reset();
		Pending.bRescan = true;
	}
	if (Pending.bRescan || !Pending.Names.IsEmpty())
	{
		NextScan = FMath::Min(NextScan, Now + SettleSeconds);
		bInvalidated |= InFlight.IsValid();
	}
	if (!Watcher.IsActive() && Now >= NextRegistration)
	{
		NextRegistration = Now + FallbackSeconds;
		if (Storage.PreparePlacementDirectory())
		{
			Watcher.Start(Storage.PlacementDirectory);
		}
		NextScan = FMath::Min(NextScan, Now + SettleSeconds);
	}
#else
	// Document providers do not reliably produce directory events. Use polling and a foreground rescan.
	if (Now >= NextRegistration)
	{
		NextRegistration = Now + ReconcileSeconds;
		Storage.PreparePlacementDirectory();
	}
#endif
}

FInventoryChanges FInstallationDiscovery::Tick()
{
	const double Now = FPlatformTime::Seconds();
	if (Now >= NextPoll)
	{
		Poll(Now);
	}
	FInventoryChanges Changes;
	if (InFlight.IsReady())
	{
		FScan Result = InFlight.Consume();
		if (bInvalidated)
		{
			// A later write or native notification superseded this read. Never revive a retired version.
			bInvalidated = false;
			NextScan = Now;
		}
		else
		{
			Changes = Apply(MoveTemp(Result));
		}
	}

	if (!InFlight.IsValid() && Now >= NextScan)
	{
		NextScan = Now + (Watcher.IsActive() || !bPlacement ? ReconcileSeconds : FallbackSeconds);
		InFlight = Async(EAsyncExecution::ThreadPool, [this, Previous = Files, Events = MoveTemp(Pending)]
		                 { return Scan(Previous, Events, false); });
		Pending = {};
	}
	return Changes;
}

void FInstallationDiscovery::Shutdown()
{
	Watcher.Stop();
	bStopping.Store(true);
	if (InFlight.IsValid())
	{
		InFlight.Wait();
		InFlight.Reset();
	}
}

FInstallationDiscovery::FScan FInstallationDiscovery::Scan(const TArray<FObservation>& Previous,
                                                           const IO::FDirectoryChanges& Changes, bool bStartup) const
{
	FScan Result;
	TArray<FString> Paths;
	if (!Storage.Enumerate(true, Paths))
	{
		return Result;
	}
	const int32 ManagedCount = Paths.Num();
	if (bPlacement && !Storage.Enumerate(false, Paths))
	{
		return Result;
	}

	IPlatformFile& Platform = IPlatformFile::GetPlatformPhysical();
	Result.Files.Reserve(Paths.Num());
	for (int32 Index = 0; Index < Paths.Num(); ++Index)
	{
		if (bStopping.Load())
		{
			return Result;
		}
		const bool bManaged = Index < ManagedCount;
		FObservation& Current = Result.Files.AddDefaulted_GetRef();
		Current.Path = MoveTemp(Paths[Index]);
		Current.Stamp = Platform.GetStatData(*Current.Path);
		Current.bManaged = bManaged;
		if (bManaged)
		{
			Current.Receipt = Storage.ReceiptStamp(Current.Path);
		}
		const FObservation* Old = Find(Previous, Current.Path);
		const bool bNotified = !bManaged && Changes.Names.Contains(FPaths::GetCleanFilename(Current.Path));
		const bool bSame = Old && Old->bManaged == bManaged && SameStamp(Old->Stamp, Current.Stamp) &&
		                   SameReceipt(Old->Receipt, Current.Receipt);
		const bool bChanged = bNotified || !bSame;
		if (bSame)
		{
			Current.Rejection = Old->Rejection;
		}
		// A new PIE startup may have a newly generated host release even if a previously rejected file is unchanged.
		const bool bRetryRejected = bStartup && Old && Old->Package.Path.IsEmpty();
		Current.Attempts = bChanged || bRetryRejected ? InspectionAttempts : Old->Attempts;
		if (Old && (!bManaged || bSame))
		{
			Current.Package = Old->Package;
		}
		if (!bStartup && bChanged)
		{
			// Keep the last stable record while an in-place replacement is still being written.
			Result.bRetry = true;
			continue;
		}
		if (Current.Attempts == 0)
		{
			continue;
		}

		FModInstallation Package;
		FInspectionFailure Failure;
		const bool bValid = Storage.ReadPackage(Current.Path, bManaged, Package, Failure);
		const FFileStatData After = Platform.GetStatData(*Current.Path);
		if (!SameStamp(Current.Stamp, After) || Platform.IsSymlink(*Current.Path) == ESymlinkResult::Symlink ||
		    (bManaged && !SameReceipt(Current.Receipt, Storage.ReceiptStamp(Current.Path))))
		{
			// A writer raced archive inspection. The next scan must see another matching observation.
			Current.Stamp = After;
			Current.Attempts = InspectionAttempts;
			Result.bRetry = true;
			continue;
		}
		if (!bValid)
		{
			Current.Package = FModInstallation();
			// An incompatible host explains a startup exclusion immediately. A partial copy can instead
			// look malformed or fail a digest check, so wait for all retries before reporting those.
			if (--Current.Attempts == 0 || (bStartup && Failure.bIncompatible))
			{
				Current.Rejection = LogField(Failure.Detail);
			}
			Result.bRetry |= Current.Attempts > 0;
			continue;
		}
		Current.Attempts = 0;
		Current.Rejection.Reset();
		Current.Package = MoveTemp(Package);
	}
	Result.Files.Sort([](const FObservation& A, const FObservation& B) { return EarlierPath(A.Path, B.Path); });
	Result.bComplete = true;
	return Result;
}

FInventoryChanges FInstallationDiscovery::Apply(FScan Result)
{
	FInventoryChanges Changes;
	if (!Result.bComplete || Result.bRetry)
	{
		NextScan = FMath::Min(NextScan, FPlatformTime::Seconds() + SettleSeconds);
	}
	if (!Result.bComplete)
	{
		return Changes;
	}

	// Only complete, non-superseded scans reach Apply. Recheck rejected files in case a replacement
	// arrived while the worker was inspecting another archive or waiting for the game thread.
	for (const FObservation& Current : Result.Files)
	{
		if (Current.Rejection.IsEmpty())
		{
			continue;
		}
		const FObservation* Old = Find(Files, Current.Path);
		if (Old && Old->Rejection == Current.Rejection && SameStamp(Old->Stamp, Current.Stamp) &&
		    SameReceipt(Old->Receipt, Current.Receipt))
		{
			continue;
		}
		IPlatformFile& Platform = IPlatformFile::GetPlatformPhysical();
		if (Platform.IsSymlink(*Current.Path) == ESymlinkResult::Symlink ||
		    !SameStamp(Current.Stamp, Platform.GetStatData(*Current.Path)) ||
		    (Current.bManaged && !SameReceipt(Current.Receipt, Storage.ReceiptStamp(Current.Path))))
		{
			NextScan = FPlatformTime::Seconds();
			continue;
		}
		UE_LOG(LogModDiscovery, Warning, TEXT("Rejected mod '%s' %s"), *ArchiveLabel(Current.Path, Current.bManaged),
		       *Current.Rejection);
	}

	for (const FObservation& Old : Files)
	{
		if (Old.Package.Path.IsEmpty())
		{
			continue;
		}
		const FObservation* Current = Find(Result.Files, Old.Path);
		if (!Current || Current->Package.Path.IsEmpty() ||
		    (Current->Attempts == 0 && (Old.Attempts > 0 || !SameStamp(Old.Stamp, Current->Stamp))))
		{
			Changes.Removed.Add(Old.Package);
		}
	}
	Changes.bChanged = !Changes.Removed.IsEmpty();
	if (!Changes.bChanged)
	{
		Changes.bChanged = Result.Files.ContainsByPredicate(
		    [this](const FObservation& Current)
		    {
			    const FObservation* Old = Find(Files, Current.Path);
			    return !Current.Package.Path.IsEmpty() && (!Old || Old->Package.Path.IsEmpty());
		    });
	}
	Files = MoveTemp(Result.Files);
	return Changes;
}

TArray<FModInstallation> FInstallationDiscovery::Snapshot() const
{
	TArray<FModInstallation> Result;
	Result.Reserve(Files.Num());
	for (const FObservation& File : Files)
	{
		if (!File.Package.Path.IsEmpty())
		{
			Result.Add(File.Package);
		}
	}
	return Result;
}

void FInstallationDiscovery::InvalidateScan()
{
	bInvalidated |= InFlight.IsValid();
}

void FInstallationDiscovery::Add(const FModInstallation& Package)
{
	InvalidateScan();
	FObservation Item;
	Item.Path = Package.Path;
	Item.Stamp = IPlatformFile::GetPlatformPhysical().GetStatData(*Item.Path);
	Item.bManaged = Package.bManaged;
	if (Item.bManaged)
	{
		Item.Receipt = Storage.ReceiptStamp(Item.Path);
	}
	Item.Package = Package;
	const int32 Index = Algo::LowerBoundBy(Files, Item.Path, &FObservation::Path, EarlierPath);
	if (Files.IsValidIndex(Index) && Files[Index].Path.Equals(Item.Path, ESearchCase::CaseSensitive))
	{
		Files[Index] = MoveTemp(Item);
	}
	else
	{
		Files.Insert(MoveTemp(Item), Index);
	}
}

void FInstallationDiscovery::Forget(const FString& Path)
{
	InvalidateScan();
	Files.RemoveAll([&Path](const FObservation& Item) { return Item.Path.Equals(Path, ESearchCase::CaseSensitive); });
}

bool FInstallationDiscovery::IsCurrent(const FString& Path) const
{
	const FObservation* File = Find(Files, Path);
	return File && !File->Package.Path.IsEmpty() && File->Attempts == 0 &&
	       SameStamp(File->Stamp, IPlatformFile::GetPlatformPhysical().GetStatData(*Path)) &&
	       (!File->bManaged || SameReceipt(File->Receipt, Storage.ReceiptStamp(Path)));
}
} // namespace Mod::Management::Private
