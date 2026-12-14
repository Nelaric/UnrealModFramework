// Copyright (c) 2026 Nelaric Contributors
/** @file ModDistributionSteam.cpp
 * @brief Registers the Steam provider and drains game-thread work before
 * the host tears down its Steam client.
 */
#include "Modules/ModuleManager.h"

#if UMF_WITH_STEAM_WORKSHOP
#include "WorkshopRequest.h"

#include "Containers/Ticker.h"
#include "Misc/CoreDelegates.h"

namespace Mod::Distribution::Steam
{
/// Keeps each request alive independently of its provider instance.
using FPendingRequests = TArray<TSharedRef<FWorkshopRequest>>;

/// One configured distribution instance backed by the host's Steam login.
class FSteamProvider final : public IProvider
{
public:
	FSteamProvider(FName InInstance, TWeakPtr<FPendingRequests> InPending)
	    : Instance(InInstance), Pending(MoveTemp(InPending))
	{
	}

	bool Supports(EModProviderOperation Operation) const override
	{
		switch (Operation)
		{
		case EModProviderOperation::Search:
		case EModProviderOperation::Details:
		case EModProviderOperation::Download:
		case EModProviderOperation::Subscribe:
		case EModProviderOperation::Unsubscribe:
		case EModProviderOperation::Subscriptions:
		case EModProviderOperation::Publish:
		case EModProviderOperation::Statistics:
		case EModProviderOperation::CheckConnection:
			return true;
		case EModProviderOperation::Versions:
			// The baseline SDK exposes the current release only.
			return false;
		default:
			return false;
		}
	}

	TFunction<void()> Execute(const FProviderContext& Context, const FModProviderRequest& Request, FProgress Progress,
	                          FComplete Complete) override
	{
		const TSharedPtr<FPendingRequests> Active = Pending.Pin();
		if (!Active || !Supports(Request.Operation))
		{
			FModProviderResult Result;
			Result.bSuccess = false;
			Result.ErrorCode = Active ? TEXT("Unsupported") : TEXT("ProviderUnavailable");
			Result.Error = Active ? TEXT("Steam Workshop does not support this operation.")
			                      : TEXT("The Steam Workshop provider is shutting down.");
			if (Complete)
			{
				Complete(MoveTemp(Result));
			}
			return {};
		}

		const TSharedRef<FWorkshopRequest> Job =
		    MakeShared<FWorkshopRequest>(Request, MoveTemp(Progress), MoveTemp(Complete));
		Active->Add(Job);
		Job->Start(Context, Instance);
		return [Weak = TWeakPtr<FWorkshopRequest>(Job)]()
		{
			if (const TSharedPtr<FWorkshopRequest> Running = Weak.Pin())
			{
				Running->Cancel();
			}
		};
	}

private:
	FName Instance;
	TWeakPtr<FPendingRequests> Pending;
};

/// Coordinates lifetime with the provider registry and host engine shutdown.
class FSteamDistributionModule final : public IModuleInterface
{
public:
	void StartupModule() override
	{
		FModuleManager::LoadModuleChecked<IModuleInterface>(TEXT("ModDistribution"));
		Pending = MakeShared<FPendingRequests>();
		const TWeakPtr<FPendingRequests> Weak = Pending;
		if (!RegisterProviderFactory(TEXT("Steam"), [Weak](FName Instance) -> TSharedPtr<IProvider>
		                             { return MakeShared<FSteamProvider>(Instance, Weak); }))
		{
			Pending.Reset();
			return;
		}

		Ticker =
		    FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateRaw(this, &FSteamDistributionModule::Tick));
		FCoreDelegates::OnPreExit.AddRaw(this, &FSteamDistributionModule::Stop);
	}

	void ShutdownModule() override
	{
		FCoreDelegates::OnPreExit.RemoveAll(this);
		Stop();
	}

	bool SupportsDynamicReloading() override
	{
		return false;
	}

private:
	bool Tick(float)
	{
		// Completion may enqueue another request and reallocate the array.
		// Hold a separate reference and defer newly appended jobs to next tick.
		for (int32 Index = Pending->Num() - 1; Index >= 0; --Index)
		{
			const TSharedRef<FWorkshopRequest> Job = (*Pending)[Index];
			if (Job->Tick())
			{
				Pending->RemoveAtSwap(Index, 1, EAllowShrinking::No);
			}
		}
		return true;
	}

	void Stop()
	{
		if (!Pending)
		{
			return;
		}
		FTSTicker::RemoveTicker(Ticker);
		FPendingRequests Remaining = MoveTemp(*Pending);
		Pending.Reset();
		if (FModuleManager::Get().IsModuleLoaded(TEXT("ModDistribution")))
		{
			UnregisterProviderFactory(TEXT("Steam"));
		}
		for (const TSharedRef<FWorkshopRequest>& Job : Remaining)
		{
			Job->Shutdown();
		}
	}

	TSharedPtr<FPendingRequests> Pending;
	FTSTicker::FDelegateHandle Ticker;
};
} // namespace Mod::Distribution::Steam

IMPLEMENT_MODULE(Mod::Distribution::Steam::FSteamDistributionModule, ModDistributionSteam)
#else
// Leave the factory unregistered when the host engine omits Steamworks.
IMPLEMENT_MODULE(FDefaultModuleImpl, ModDistributionSteam)
#endif
