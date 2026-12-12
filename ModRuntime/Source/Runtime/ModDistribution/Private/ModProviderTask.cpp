// Copyright (c) 2026 Nelaric Contributors
/** @file ModProviderTask.cpp
 * @brief Preserves Blueprint proxy lifetime across inline completion, player changes and cancellation.
 */
#include "ModProviderTask.h"

#include "Engine/LocalPlayer.h"
#include "GameFramework/PlayerController.h"
#include "ModSessionState.h"
#include "UObject/StrongObjectPtr.h"

UModProviderTask* UModProviderTask::Create(APlayerController* Controller, FName Provider)
{
	UModProviderTask* Task = NewObject<UModProviderTask>();
	Task->Instance = Provider;
	Task->bServer = Controller == nullptr;
	Task->Player = IsValid(Controller) ? Controller->GetLocalPlayer() : nullptr;
	return Task;
}

UModProviderTask* UModProviderTask::ExecuteModProviderRequest(APlayerController* Controller, FName Provider,
                                                             const FModProviderRequest& Request)
{
	UModProviderTask* Task = Create(Controller, Provider);
	Task->Input = Request;
	return Task;
}

UModProviderTask* UModProviderTask::RefreshModProviderSession(APlayerController* Controller, FName Provider)
{
	UModProviderTask* Task = Create(Controller, Provider);
	Task->bRefresh = true;
	return Task;
}

void UModProviderTask::Activate()
{
	if (bActivated)
	{
		return;
	}
	bActivated = true;
	if (bCancelRequested)
	{
		Finish(Mod::Distribution::Private::Failure(TEXT("Cancelled"), TEXT("The task was cancelled before activation.")));
		return;
	}
	if (!bServer && !Player.IsValid())
	{
		Finish(Mod::Distribution::Private::Failure(TEXT("InvalidPlayer"), TEXT("A local player is required.")));
		return;
	}

	// The completion owns the proxy even for a server without a game instance or a world context.
	Mod::Distribution::FComplete Done = [Task = TStrongObjectPtr<UModProviderTask>(this)](FModProviderResult Result)
	{
		Task->Finish(MoveTemp(Result));
	};
	TFunction<void()> CancelAction;
	if (bRefresh)
	{
		CancelAction = Mod::Distribution::RefreshSession(Player.Get(), Instance, MoveTemp(Done));
	}
	else
	{
		CancelAction = Mod::Distribution::Execute(
		    Player.Get(), Instance, Input,
		    [this](int64 Bytes, int64 TotalBytes)
		    {
			    Report(Bytes, TotalBytes);
		    },
		    MoveTemp(Done));
	}

	if (!bFinished)
	{
		Stop = MoveTemp(CancelAction);
		if (bCancelRequested)
		{
			Cancel();
		}
	}
}

void UModProviderTask::Cancel()
{
	if (bFinished)
	{
		return;
	}
	bCancelRequested = true;
	if (Stop)
	{
		TFunction<void()> CancelAction = MoveTemp(Stop);
		CancelAction();
	}
}

void UModProviderTask::Report(int64 Bytes, int64 TotalBytes)
{
	if (!bFinished && !bCancelRequested)
	{
		Transferred = Bytes;
		Total = TotalBytes;
		OnProgress.Broadcast(Transferred, Total, FModProviderResult());
	}
}

void UModProviderTask::Finish(FModProviderResult Result)
{
	if (bFinished)
	{
		return;
	}
	bFinished = true;
	Stop = nullptr;
	if (Result.bSuccess)
	{
		OnSucceeded.Broadcast(Transferred, Total, Result);
	}
	else if (Result.ErrorCode == TEXT("Cancelled"))
	{
		OnCancelled.Broadcast(Transferred, Total, Result);
	}
	else
	{
		OnFailed.Broadcast(Transferred, Total, Result);
	}
	SetReadyToDestroy();
}
