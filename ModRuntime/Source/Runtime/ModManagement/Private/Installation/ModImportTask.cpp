// Copyright (c) 2026 Nelaric Contributors
/** @file ModImportTask.cpp
 * @brief Bridges local import notifications to a Blueprint async proxy without exposing UObjects to copy workers.
 */
#include "ModImportTask.h"

#include "InstallationStorage.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UObjectGlobals.h"

UModImportTask* UModImportTask::ImportMod(const FString& ModPath)
{
	check(IsInGameThread());
	UModImportTask* Task = NewObject<UModImportTask>();
	Task->Source = ModPath;
	Task->Progress = MakeShared<Mod::Management::Private::FImportProgress, ESPMode::ThreadSafe>();
	return Task;
}

void UModImportTask::Activate()
{
	check(IsInGameThread());
	if (bActivated)
	{
		return;
	}
	bActivated = true;

	Mod::Management::Private::FInstallRequest Request;
	Request.Source = MoveTemp(Source);
	if (Progress)
	{
		Request.Progress = Progress.ToSharedRef();
	}
	else
	{
		Progress = Request.Progress;
	}
	Request.Report = [this](int64 Copied, int64 Total)
	{
		OnProgress.Broadcast(Copied, Total, FModInstallation(), FString());
	};

	// The factory has no world-context argument. Keep one strong reference on the game thread until delivery,
	// including synchronous policy rejection and cancellation during module shutdown.
	Request.Done = [Task = TStrongObjectPtr<UModImportTask>(this)](bool bSuccess, FModInstallation Package,
	                                                              FString Error)
	{
		const int64 Copied = Task->Progress->Copied.Load();
		const int64 Total = Task->Progress->Total.Load();
		const bool bCancelled = Task->Progress->bCancelled.Load();
		Task->Progress.Reset();
		if (bSuccess)
		{
			Task->OnSucceeded.Broadcast(Copied, Total, Package, FString());
		}
		else if (bCancelled)
		{
			Task->OnCancelled.Broadcast(Copied, Total, FModInstallation(), Error);
		}
		else
		{
			Task->OnFailed.Broadcast(Copied, Total, FModInstallation(), Error);
		}
		Task->SetReadyToDestroy();
	};
	Mod::Management::Private::StartLocalImport(MoveTemp(Request));
}

void UModImportTask::Cancel()
{
	check(IsInGameThread());
	if (Progress)
	{
		Progress->bCancelled.Store(true);
	}
}
