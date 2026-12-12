// Copyright (c) 2026 Nelaric Contributors
/** @file ModManagementModule.cpp
 * @brief Owns the process inventory, game-thread commit queue and startup
 * package source across GameInstances.
 */
#include "InstallationDiscovery.h"

#include "Async/Async.h"
#include "Containers/Map.h"
#include "Containers/Ticker.h"
#include "CoreGlobals.h"
#include "HAL/PlatformTime.h"
#include "InstallationStorage.h"
#include "Misc/CoreDelegates.h"
#include "Misc/Paths.h"
#include "ModDistributionSettings.h"
#include "ModInstallation.h"
#include "ModLoader.h"
#include "ModProfiles.h"
#include "Modules/ModuleManager.h"
#include "Templates/UniquePtr.h"

DEFINE_LOG_CATEGORY_STATIC(LogModManagementInstallation, Log, All);

namespace Mod::Management::Private
{
namespace
{
/** @brief Owns a request at a stable address until its worker returns.
 * @details Only the game thread invokes or destroys the callbacks,
 * including Blueprint references.
 */
struct FInstallJob
{
	explicit FInstallJob(FInstallRequest InRequest) : Request(MoveTemp(InRequest))
	{
	}

	/** @brief Delivers at most one update per tick, including the last sample
	 * before a possible commit.
	 */
	void ReportProgress()
	{
		const FImportProgress& Progress = *Request.Progress;
		if (!Request.Report || Progress.bCancelled.Load())
		{
			return;
		}
		const int64 Copied = Progress.Copied.Load();
		const int64 Total = Progress.Total.Load();
		if (Copied != LastCopied || Total != LastTotal)
		{
			LastCopied = Copied;
			LastTotal = Total;
			Request.Report(Copied, Total);
		}
	}

	FInstallRequest Request;
	TFuture<FPreparedInstallation> Worker;
	int64 LastCopied = -1;
	int64 LastTotal = -1;
};

/** @brief A weak lease identifies the exact mount even after the loader
 * withdraws it from new users.
 */
struct FTrackedMount
{
	FString Path;
	TWeakPtr<const Loader::FMountedPackage> Lease;
	bool bSourceRemoved = false;
};

bool SourceAllowed(const FInstallRequest& Request, FString& Error)
{
	if (Request.Provider.IsNone())
	{
		if (!Distribution::GetSettings().bEnableModImport)
		{
			Error = TEXT("Local mod import is disabled.");
			return false;
		}
	}
	else
	{
		FModProviderSettings Settings;
		if (!Distribution::GetProviderSettings(Request.Provider, Settings))
		{
			Error = TEXT("Platform downloads or the requested provider are disabled or unavailable.");
			return false;
		}
	}
	return true;
}
} // namespace

/** @brief Serializes all publication, removal and event delivery on the game
 * thread.
 * @details Workers can run concurrently but never mutate the live inventory
 * or use the loader's mount APIs.
 */
class FModManagementModule final : public IModuleInterface
{
public:
	void StartupModule() override
	{
		if (IsRunningCommandlet())
		{
			return;
		}

		LoaderModule = &Loader::IModLoaderModule::Get();
		LoaderModule->StartupPackageSource().BindRaw(this, &FModManagementModule::SupplyStartupPackages);
		LoadHandle = LoaderModule->OnLoadCompleted().AddRaw(this, &FModManagementModule::RememberMounts);
		Storage.Recover();
		bRunning = true;
		ForegroundHandle = FCoreDelegates::ApplicationHasEnteredForegroundDelegate.AddRaw(
		    &Discovery, &FInstallationDiscovery::RequestRescan);
		ExitHandle = FCoreDelegates::OnEnginePreExit.AddRaw(this, &FModManagementModule::Stop);
		Ticker = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateRaw(this, &FModManagementModule::Tick));
	}

	void ShutdownModule() override
	{
		FCoreDelegates::OnEnginePreExit.Remove(ExitHandle);
		Stop();
		Changed.Clear();
	}

	bool SupportsDynamicReloading() override
	{
		return false;
	}

	TArray<FModInstallation> Snapshot()
	{
		EnsureInventory();
		return Discovery.Snapshot();
	}

	void Start(FInstallRequest Request)
	{
		if (!bRunning || Request.Progress->bCancelled.Load())
		{
			Request.Progress->bCancelled.Store(true);
			Request.Done(false, FModInstallation(), TEXT("Installation cancelled."));
			return;
		}
		FString Error;
		if (!SourceAllowed(Request, Error) || Request.Source.IsEmpty())
		{
			if (Error.IsEmpty())
			{
				Error = TEXT("A mod source path is required.");
			}
			Request.Done(false, FModInstallation(), MoveTemp(Error));
			return;
		}

		TUniquePtr<FInstallJob> Job = MakeUnique<FInstallJob>(MoveTemp(Request));
		// Jobs remain heap-owned until their futures are consumed, even if callbacks append more jobs.
		Job->Worker =
		    Async(EAsyncExecution::ThreadPool, [this, Input = &Job->Request] { return Storage.Prepare(*Input); });
		Jobs.Add(MoveTemp(Job));
	}

	bool Remove(const FGuid& Guid, const FString& Version, FString& Error)
	{
		Error.Reset();
		if (!bRunning || !Guid.IsValid() || Version.IsEmpty())
		{
			Error = TEXT("Removal requires a running installation service, a valid GUID and an exact version.");
			return false;
		}
		const TArray<FModInstallation> Installed = Snapshot();
		const FModInstallation* Package =
		    Installed.FindByPredicate([&Guid, &Version](const FModInstallation& Item)
		                              { return Item.bManaged && Item.Guid == Guid && Item.Version == Version; });
		if (!Package)
		{
			Error = TEXT("This managed version was not found. Remove manually placed files from Mods yourself.");
			return false;
		}
		const TMap<FGuid, FString> Pins = GetPinnedVersions();
		if (const FString* Pin = Pins.Find(Guid); Pin && *Pin == Version)
		{
			Error = TEXT("Unpin this version before removing it.");
			return false;
		}
		if (IsInUse(*Package))
		{
			Error = TEXT("This mod version is mounted or still unloading. Release it before removal.");
			return false;
		}
		if (!Discovery.IsCurrent(Package->Path))
		{
			Discovery.RequestRescan();
			Error = TEXT("The installed file changed after inspection. Retry after discovery completes.");
			return false;
		}
		if (!Storage.Retire(*Package, Error))
		{
			return false;
		}
		Discovery.Forget(Package->Path);
		bDirty = true;
		return true;
	}

	FSimpleMulticastDelegate Changed;

private:
	void Stop()
	{
		if (!bRunning)
		{
			return;
		}
		bRunning = false;
		FTSTicker::RemoveTicker(Ticker);
		FCoreDelegates::ApplicationHasEnteredForegroundDelegate.Remove(ForegroundHandle);
		if (LoaderModule->StartupPackageSource().IsBoundToObject(this))
		{
			LoaderModule->StartupPackageSource().Unbind();
		}
		LoaderModule->OnLoadCompleted().Remove(LoadHandle);
		for (const TUniquePtr<FInstallJob>& Job : Jobs)
		{
			Job->Request.Progress->bCancelled.Store(true);
		}
		Discovery.Shutdown();
		// No worker waits for a game-thread callback. Drain before the thread pool and UObject system shut down.
		while (!Jobs.IsEmpty())
		{
			TUniquePtr<FInstallJob> Job = Jobs.Pop(EAllowShrinking::No);
			Job->Worker.Wait();
			Finish(*Job);
		}
		Mounts.Reset();
		LoaderModule = nullptr;
	}

	void EnsureInventory()
	{
		if (bRunning && !bInitialized)
		{
			Refresh();
		}
	}

	void Refresh()
	{
		bInitialized = true;
		Receive(Discovery.Refresh(Distribution::GetSettings().bEnableLocalModPlacement));
	}

	void SupplyStartupPackages(TArray<FString>& Paths, Loader::FLoadPolicy& Policy)
	{
		Refresh();
		SelectPackages(Discovery.Snapshot(), Paths, Policy);
	}

	void RememberMounts(Loader::ELoadOrigin, const FString&, TConstArrayView<Loader::FLoadResult> Results)
	{
		for (const Loader::FLoadResult& Result : Results)
		{
			if (!Result.IsSuccess() || Result.bAlreadyMounted)
			{
				continue;
			}
			const FString& Id = Result.Package.ModId;
			if (TSharedPtr<const Loader::FMountedPackage> Lease = LoaderModule->PinMountedPackage(Id))
			{
				// A repeated load of identical bytes at another path must not change which source owns the mount.
				FTrackedMount& Mount = Mounts.FindOrAdd(Id);
				Mount.Path = FPaths::ConvertRelativePathToFull(Result.Path);
				Mount.Lease = Lease;
				Mount.bSourceRemoved = false;
			}
		}
	}

	bool IsInUse(const FModInstallation& Package) const
	{
		// Withdrawn packages disappear from GetMountedPackages before the final world lease drains.
		const FTrackedMount* Mount = Mounts.Find(Package.ModId);
		TSharedPtr<const Loader::FMountedPackage> Live = Mount ? Mount->Lease.Pin() : nullptr;
		if (!Live)
		{
			Live = LoaderModule->PinMountedPackage(Package.ModId);
		}
		return Live && Live->Guid == Package.Guid && Live->Version == Package.Version;
	}

	void Receive(const FInventoryChanges& Changes)
	{
		bDirty |= Changes.bChanged;
		for (const FModInstallation& Removed : Changes.Removed)
		{
			FTrackedMount* Mount = Mounts.Find(Removed.ModId);
			if (Mount && FPaths::IsSamePath(Mount->Path, Removed.Path))
			{
				const TSharedPtr<const Loader::FMountedPackage> Live = Mount->Lease.Pin();
				if (Live && Live->Guid == Removed.Guid && Live->Version == Removed.Version)
				{
					Mount->bSourceRemoved = true;
					NextUnload = 0;
				}
			}
		}
	}

	/** @brief Requests unload only for the mount that actually used the removed
	 * file.
	 * @details The loader defers leased packages. A required consumer may
	 * itself be leaving this batch.
	 */
	void UnloadRemoved()
	{
		const double Now = FPlatformTime::Seconds();
		if (Now < NextUnload || LoaderModule->IsRestartRequired())
		{
			return;
		}
		NextUnload = Now + 2.0;
		TArray<FString> Withdraw;
		for (auto It = Mounts.CreateIterator(); It; ++It)
		{
			if (!It.Value().Lease.IsValid())
			{
				It.RemoveCurrent();
			}
			else if (It.Value().bSourceRemoved)
			{
				Withdraw.Add(It.Key());
			}
		}
		for (const FString& Id : Withdraw)
		{
			// Callbacks can change the mount table. Never keep a map reference or strong lease across unload.
			const FTrackedMount* Pending = Mounts.Find(Id);
			if (!Pending || !Pending->bSourceRemoved)
			{
				continue;
			}
			const TWeakPtr<const Loader::FMountedPackage> Lease = Pending->Lease;
			FString Error;
			if (!Lease.IsValid() || LoaderModule->RequestUnload(Id, Error))
			{
				if (FTrackedMount* Mount = Mounts.Find(Id); Mount && Mount->Lease.Pin() == Lease.Pin())
				{
					Mount->bSourceRemoved = false;
				}
			}
			else
			{
				UE_LOG(LogModManagementInstallation, Verbose, TEXT("Cannot unload removed mod %s yet. %s"), *Id,
				       *Error);
			}
		}
	}

	void Finish(FInstallJob& Job)
	{
		FPreparedInstallation Prepared = Job.Worker.Consume();
		FInstallRequest& Request = Job.Request;
		if (Request.Progress->bCancelled.Load())
		{
			Prepared.Error = TEXT("Installation cancelled.");
		}
		// A repeat local import is idempotent. A manually placed file is not a durable imported copy.
		if (Prepared.Error.IsEmpty() && Request.Provider.IsNone() && SourceAllowed(Request, Prepared.Error))
		{
			for (const auto& Existing : Snapshot())
			{
				if (Existing.bManaged && Existing.Guid == Prepared.Package.Guid &&
				    Existing.Version == Prepared.Package.Version)
				{
					const bool bSameArchive = Existing.ArchiveSha256 == Prepared.Package.ArchiveSha256;
					Storage.Discard(Prepared);
					if (!bSameArchive)
					{
						Request.Done(false, {},
						             TEXT("Another archive is already installed with this GUID and version."));
						return;
					}
					Request.Done(true, Existing, {});
					return;
				}
			}
		}
		// Preferences, provider availability and the set of installed versions may all change during a copy.
		if (Prepared.Error.IsEmpty() && SourceAllowed(Request, Prepared.Error) &&
		    CanPublish(Prepared.Package, Prepared.Error) && Storage.Commit(Prepared))
		{
			Discovery.Add(Prepared.Package);
			bDirty = true;
			Request.Done(true, MoveTemp(Prepared.Package), FString());
			return;
		}
		Storage.Discard(Prepared);
		Request.Done(false, FModInstallation(), MoveTemp(Prepared.Error));
	}

	bool CanPublish(const FModInstallation& Package, FString& Error)
	{
		for (const FModInstallation& Existing : Snapshot())
		{
			if (Existing.bManaged && Existing.Guid == Package.Guid && Existing.Version == Package.Version)
			{
				Error = TEXT("This mod GUID and version are already installed.");
				return false;
			}
		}
		return true;
	}

	bool Tick(float)
	{
		EnsureInventory();
		Receive(Discovery.Tick());
		UnloadRemoved();
		// A progress listener can cancel at the last sample. A terminal listener can submit another transfer.
		for (int32 Index = Jobs.Num() - 1; Index >= 0; --Index)
		{
			const bool bReady = Jobs[Index]->Worker.IsReady();
			Jobs[Index]->ReportProgress();
			if (bReady)
			{
				TUniquePtr<FInstallJob> Completed = MoveTemp(Jobs[Index]);
				Jobs.RemoveAt(Index, EAllowShrinking::No);
				Finish(*Completed);
			}
		}
		if (bDirty)
		{
			// Changes made by a listener are delivered next tick instead of recursively broadcasting.
			bDirty = false;
			Changed.Broadcast();
		}
		return true;
	}

	FInstallationStorage Storage;
	FInstallationDiscovery Discovery{Storage};
	Loader::IModLoaderModule* LoaderModule = nullptr;
	TMap<FString, FTrackedMount> Mounts;
	TArray<TUniquePtr<FInstallJob>> Jobs;
	FTSTicker::FDelegateHandle Ticker;
	FDelegateHandle ExitHandle;
	FDelegateHandle LoadHandle;
	FDelegateHandle ForegroundHandle;
	double NextUnload = 0;
	bool bRunning = false;
	bool bInitialized = false;
	bool bDirty = false;
};

static FModManagementModule& InstallationService()
{
	check(IsInGameThread());
	// A monolithic host can construct a reflected subsystem before the plugin's normal load phase.
	// Resolve the inventory on first use so StartupModule binds its loader delegates before returning.
	return FModuleManager::LoadModuleChecked<FModManagementModule>(TEXT("ModManagement"));
}

void StartLocalImport(FInstallRequest Request)
{
	check(Request.Provider.IsNone() && Request.ItemId.IsEmpty());
	InstallationService().Start(MoveTemp(Request));
}
} // namespace Mod::Management::Private

namespace Mod::Management
{
TArray<FModInstallation> GetInstallations()
{
	return Private::InstallationService().Snapshot();
}

bool RemoveInstallation(const FGuid& Guid, const FString& Version, FString& Error)
{
	return Private::InstallationService().Remove(Guid, Version, Error);
}

FSimpleMulticastDelegate& OnInstallationsChanged()
{
	return Private::InstallationService().Changed;
}

void InstallDownload(const FString& Path, FName Provider, const FString& ItemId,
                     TFunction<void(bool, FModInstallation, FString)> Done)
{
	check(IsInGameThread());
	if (!Done)
	{
		return;
	}
	// Never let a download with missing provenance fall through to the separate local import policy.
	if (Provider.IsNone() || ItemId.IsEmpty())
	{
		Done(false, FModInstallation(), TEXT("A download requires a provider and item identifier."));
		return;
	}
	Private::FInstallRequest Request;
	Request.Source = Path;
	Request.Provider = Provider;
	Request.ItemId = ItemId;
	Request.Done = MoveTemp(Done);
	Private::InstallationService().Start(MoveTemp(Request));
}
} // namespace Mod::Management

IMPLEMENT_MODULE(Mod::Management::Private::FModManagementModule, ModManagement);
