// Copyright (c) 2026 Nelaric Contributors
/** @file ModDistribution.cpp
 * @brief Registers provider types, resolves configured instances and
 * dispatches cancellable game-thread operations.
 */
#include "ModProvider.h"

#include "Containers/Ticker.h"
#include "HAL/FileManager.h"
#include "Http/ModHttpProvider.h"
#include "Misc/Paths.h"
#include "ModProviderLibrary.h"
#include "ModSessionState.h"
#include "Modules/ModuleManager.h"

namespace Mod::Distribution
{
namespace
{
/// One type registration owns a separate adapter for each configured instance.
struct FRegistration
{
	FProviderFactory Factory;
	TMap<FName, TSharedPtr<IProvider>> Instances;
	TSet<FName> Creating;
	bool bRegistered = true;
	bool bBlueprint = false;

	TSharedPtr<IProvider> Resolve(FName Provider)
	{
		if (const TSharedPtr<IProvider>* Instance = Instances.Find(Provider))
		{
			return *Instance;
		}
		if (Creating.Contains(Provider))
		{
			return nullptr;
		}

		// A factory can query a different instance or unregister itself while it runs.
		Creating.Add(Provider);
		TSharedPtr<IProvider> Adapter = Factory(Provider);
		Creating.Remove(Provider);
		if (!Adapter || !bRegistered)
		{
			return nullptr;
		}
		Instances.Add(Provider, Adapter);
		return Adapter;
	}
};

TMap<FName, TSharedPtr<FRegistration>> Registrations;
bool bRunning = false;

bool OperationEnabled(EModProviderOperation Operation)
{
	switch (Operation)
	{
	case EModProviderOperation::Subscribe:
	case EModProviderOperation::Unsubscribe:
	case EModProviderOperation::Subscriptions:
		return GetSettings().bEnableSubscriptions;
	case EModProviderOperation::Search:
	case EModProviderOperation::Details:
	case EModProviderOperation::Versions:
	case EModProviderOperation::Download:
	case EModProviderOperation::Publish:
	case EModProviderOperation::Statistics:
	case EModProviderOperation::CheckConnection:
		return true;
	default:
		return false;
	}
}

TSharedPtr<IProvider> ResolveAdapter(const FModProviderSettings& Route, EModProviderOperation Operation)
{
	if (!OperationEnabled(Operation))
	{
		return nullptr;
	}
	const TSharedPtr<FRegistration> Registration = Registrations.FindRef(Route.Type);
	if (!Registration)
	{
		return nullptr;
	}

	const TSharedPtr<IProvider> Adapter = Registration->Resolve(Route.Provider);
	return Adapter && Adapter->Supports(Operation) && Registration->bRegistered ? Adapter : nullptr;
}

bool TargetsItem(EModProviderOperation Operation)
{
	switch (Operation)
	{
	case EModProviderOperation::Details:
	case EModProviderOperation::Versions:
	case EModProviderOperation::Download:
	case EModProviderOperation::Subscribe:
	case EModProviderOperation::Unsubscribe:
	case EModProviderOperation::Statistics:
		return true;
	default:
		return false;
	}
}

const TCHAR* RequestError(const FModProviderRequest& Request, FName Provider)
{
	const EModProviderOperation Operation = Request.Operation;
	if ((Operation == EModProviderOperation::Search || Operation == EModProviderOperation::Subscriptions ||
	     Operation == EModProviderOperation::Versions) &&
	    (Request.Page < 0 || Request.PageSize <= 0))
	{
		return TEXT("The page must be non-negative and the page size positive.");
	}
	// A game may download a direct link before the package GUID is known.
	const bool bDirect = Operation == EModProviderOperation::Download && !Request.Listing.DownloadUrl.IsEmpty();
	if (!bDirect && TargetsItem(Operation) && !Request.Listing.Guid.IsValid() && Request.Listing.ItemId.IsEmpty())
	{
		return TEXT("This operation requires a mod GUID or a remote item identifier.");
	}
	if (!Request.Listing.Provider.IsNone() && Request.Listing.Provider != Provider && !Request.Listing.ItemId.IsEmpty())
	{
		return TEXT("The remote item identifier belongs to a different provider.");
	}
	if (Operation == EModProviderOperation::Download || Operation == EModProviderOperation::Publish)
	{
		if (Request.FilePath.IsEmpty() || FPaths::IsRelative(Request.FilePath) ||
		    FPaths::GetCleanFilename(Request.FilePath).IsEmpty() ||
		    IFileManager::Get().DirectoryExists(*Request.FilePath))
		{
			return TEXT("A file transfer requires an absolute local file path.");
		}
	}
	if (Operation == EModProviderOperation::Publish)
	{
		if (!Request.Listing.Guid.IsValid())
		{
			return TEXT("Publication requires the package GUID.");
		}
		if (!IFileManager::Get().FileExists(*Request.FilePath))
		{
			return TEXT("The upload source does not exist.");
		}
	}
	return nullptr;
}

void NormalizeResponse(FName Provider, const FModProviderRequest& Request, FModProviderResult& Result)
{
	if (Request.Operation == EModProviderOperation::Download)
	{
		if (!Result.bSuccess)
		{
			Result.FilePath.Reset();
		}
		else if ((!Result.FilePath.IsEmpty() &&
		          !Result.FilePath.Equals(Request.FilePath, ESearchCase::CaseSensitive)) ||
		         !IFileManager::Get().FileExists(*Request.FilePath))
		{
			Result = Private::Failure(TEXT("DownloadFailed"), TEXT("The requested staging file was not delivered."));
			return;
		}
		else
		{
			Result.FilePath = Request.FilePath;
		}
	}

	const bool bSingleItem = TargetsItem(Request.Operation) || Request.Operation == EModProviderOperation::Publish;
	for (FModListing& Item : Result.Items)
	{
		Item.Provider = Provider;
		if (Result.bSuccess && bSingleItem && Request.Listing.Guid.IsValid() && Item.Guid.IsValid() &&
		    Item.Guid != Request.Listing.Guid)
		{
			Result = Private::Failure(TEXT("InvalidResponse"), TEXT("The returned mod GUID differs from the target."));
			return;
		}
		if (bSingleItem && Item.ItemId.IsEmpty())
		{
			Item.ItemId = Request.Listing.ItemId;
		}
		if (Result.bSuccess && Item.ItemId.IsEmpty())
		{
			Result =
			    Private::Failure(TEXT("InvalidResponse"), TEXT("A provider record is missing its remote item ID."));
			return;
		}
	}
}

struct FProviderCall;
TArray<TSharedPtr<FProviderCall>> ActiveCalls;

/** @brief One logical request may enter a silent login and retry once after
 * a definite authentication rejection.
 */
struct FProviderCall : TSharedFromThis<FProviderCall>
{
	TSharedPtr<Private::FSessionState> Session;
	TSharedPtr<IProvider> Adapter;
	FModProviderRequest Request;
	FProgress Progress;
	FComplete Complete;
	TFunction<void()> Stop;
	FDelegateHandle RevokedHandle;
	uint32 Step = 0;
	bool bRenewed = false;
	bool bCancelled = false;

	void Finish(FModProviderResult Result, bool bCancel = false)
	{
		if (!Complete)
		{
			return;
		}

		// Detach before calling external code. Both cancellation and terminal delivery may reenter dispatch.
		FComplete Deliver = MoveTemp(Complete);
		TFunction<void()> CancelAction = MoveTemp(Stop);
		bCancelled = bCancel;
		Session->OnRevoked.Remove(RevokedHandle);
		ActiveCalls.RemoveSingleSwap(AsShared());
		if (bCancel && CancelAction)
		{
			CancelAction();
		}
		Deliver(MoveTemp(Result));
	}

	void Revoke()
	{
		Finish(Private::Failure(TEXT("SessionChanged"), TEXT("The provider session changed.")), true);
	}

	void Cancel()
	{
		Finish(Private::Failure(TEXT("Cancelled"), TEXT("The provider request was cancelled.")), true);
	}

	bool CanDeliver(uint32 ExpectedStep)
	{
		if (!Complete || ExpectedStep != Step)
		{
			return false;
		}
		if (!Session->IsCurrent())
		{
			Revoke();
			return false;
		}
		return true;
	}

	void SetCancelAction(uint32 StartedStep, TFunction<void()> Action)
	{
		// An inline callback can already have completed or started the next phase.
		if (StartedStep == Step && Complete)
		{
			Stop = MoveTemp(Action);
		}
		else if (StartedStep == Step && bCancelled && Action)
		{
			Action();
		}
	}

	void Renew(FString ActionUrl)
	{
		Stop = nullptr;
		bRenewed = true;
		const uint32 LoginStep = ++Step;
		const TWeakPtr<FProviderCall> WeakCall = AsShared();
		TFunction<void()> CancelLogin =
		    Session->Refresh(false,
		                     [WeakCall, LoginStep, ActionUrl = MoveTemp(ActionUrl)](FModProviderResult Result)
		                     {
			                     const TSharedPtr<FProviderCall> Call = WeakCall.Pin();
			                     if (!Call || !Call->CanDeliver(LoginStep))
			                     {
				                     return;
			                     }
			                     if (Result.bSuccess)
			                     {
				                     Call->Dispatch();
				                     return;
			                     }
			                     if (Result.ActionUrl.IsEmpty())
			                     {
				                     Result.ActionUrl = ActionUrl;
			                     }
			                     Call->Finish(MoveTemp(Result));
		                     });
		SetCancelAction(LoginStep, MoveTemp(CancelLogin));
	}

	void Receive(FModProviderResult Result)
	{
		if (!Result.bSuccess && Result.ErrorCode == TEXT("LoginRequired") && !bRenewed && Session->Service)
		{
			Renew(MoveTemp(Result.ActionUrl));
			return;
		}
		NormalizeResponse(Session->Route.Provider, Request, Result);
		Finish(MoveTemp(Result));
	}

	void Dispatch()
	{
		Stop = nullptr;
		const FProviderContext Context = Session->Context();
		if (Session->Route.LoginMode == EModProviderLoginMode::Explicit && Context.AccessToken.IsEmpty())
		{
			if (!bRenewed && Session->Service && !Session->Credentials.AccessToken.IsEmpty())
			{
				Renew({});
				return;
			}
			Finish(Private::Failure(TEXT("LoginRequired"), TEXT("Establish an explicit provider session first.")));
			return;
		}

		// Auto tries public or ambient access first. Anonymous carries no user, token or login service.
		const uint32 RequestStep = ++Step;
		const TWeakPtr<FProviderCall> WeakCall = AsShared();
		TFunction<void()> CancelRequest = Adapter->Execute(
		    Context, Request,
		    [WeakCall, RequestStep](int64 Transferred, int64 Total)
		    {
			    const TSharedPtr<FProviderCall> Call = WeakCall.Pin();
			    if (Call && Call->CanDeliver(RequestStep) && Call->Progress)
			    {
				    Call->Progress(Transferred, Total);
			    }
		    },
		    [WeakCall, RequestStep](FModProviderResult Result)
		    {
			    const TSharedPtr<FProviderCall> Call = WeakCall.Pin();
			    if (Call && Call->CanDeliver(RequestStep))
			    {
				    Call->Receive(MoveTemp(Result));
			    }
		    });
		SetCancelAction(RequestStep, MoveTemp(CancelRequest));
	}
};
} // namespace

bool RegisterProviderFactory(FName Type, FProviderFactory Factory)
{
	if (!bRunning || Type.IsNone() || !Factory || Registrations.Contains(Type))
	{
		return false;
	}

	const TSharedPtr<FRegistration> Registration = MakeShared<FRegistration>();
	Registration->Factory = MoveTemp(Factory);
	Registrations.Add(Type, Registration);
	return true;
}

void UnregisterProviderFactory(FName Type)
{
	TSharedPtr<FRegistration> Registration;
	if (Registrations.RemoveAndCopyValue(Type, Registration))
	{
		Registration->bRegistered = false;
		Private::RevokeSessions(Type);
	}
}

bool Supports(FName Provider, EModProviderOperation Operation)
{
	FModProviderSettings Route;
	return bRunning && GetProviderSettings(Provider, Route) && ResolveAdapter(Route, Operation).IsValid();
}

TFunction<void()> Execute(ULocalPlayer* Player, FName Provider, const FModProviderRequest& Request, FProgress Progress,
                          FComplete Complete)
{
	if (!Complete)
	{
		return {};
	}
	FModProviderSettings Route;
	if (!bRunning || !GetProviderSettings(Provider, Route))
	{
		Complete(Private::Failure(TEXT("ProviderDisabled"), TEXT("The requested provider is disabled or invalid.")));
		return {};
	}
	if (const TCHAR* Error = RequestError(Request, Route.Provider))
	{
		Complete(Private::Failure(TEXT("InvalidRequest"), Error));
		return {};
	}
	const TSharedPtr<Private::FSessionState> Session = Private::ResolveSession(Player, Route);
	if (!Session)
	{
		Complete(Private::Failure(TEXT("InvalidPlayer"), TEXT("The local player is unavailable.")));
		return {};
	}
	const TSharedPtr<IProvider> Adapter = ResolveAdapter(Route, Request.Operation);
	if (!Adapter || !Session->IsCurrent())
	{
		Complete(Private::Failure(TEXT("Unsupported"), TEXT("The provider cannot perform this operation.")));
		return {};
	}

	const TSharedPtr<FProviderCall> Call = MakeShared<FProviderCall>();
	Call->Session = Session;
	Call->Adapter = Adapter;
	Call->Request = Request;
	Call->Progress = MoveTemp(Progress);
	Call->Complete = MoveTemp(Complete);
	Call->RevokedHandle = Session->OnRevoked.AddSP(Call.ToSharedRef(), &FProviderCall::Revoke);
	ActiveCalls.Add(Call);
	Call->Dispatch();
	if (!Call->Complete)
	{
		return {};
	}

	const TWeakPtr<FProviderCall> WeakCall = Call;
	return [WeakCall]()
	{
		if (const TSharedPtr<FProviderCall> Active = WeakCall.Pin())
		{
			Active->Cancel();
		}
	};
}

/** @brief Keeps the HTTP factories and player lifetime observer within the
 * module's game-thread lifetime.
 */
class FModDistributionModule final : public IModuleInterface
{
public:
	void StartupModule() override
	{
		bRunning = true;
		Private::StartupSessions();
		RegisterHttpProviders();
		RegisterProviderFactory(TEXT("Blueprint"), &UModDistributionProvider::CreateAdapter);
		PruneHandle = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda(
		                                                       [](float)
		                                                       {
			                                                       Private::PruneSessions();
			                                                       return true;
		                                                       }),
		                                                   0.25f);
	}

	void ShutdownModule() override
	{
		bRunning = false;
		FTSTicker::GetCoreTicker().RemoveTicker(PruneHandle);
		Private::ShutdownSessions();
		UnregisterProviderFactory(TEXT("Blueprint"));
		UnregisterHttpProviders();
		Registrations.Reset();
	}

private:
	FTSTicker::FDelegateHandle PruneHandle;
};
} // namespace Mod::Distribution

bool UModProviderLibrary::RegisterBlueprintFactory(FName Type, Mod::Distribution::FProviderFactory Factory)
{
	if (!Mod::Distribution::RegisterProviderFactory(Type, MoveTemp(Factory)))
	{
		return false;
	}
	Mod::Distribution::Registrations.FindChecked(Type)->bBlueprint = true;
	return true;
}

void UModProviderLibrary::UnregisterBlueprintModProvider(FName Type)
{
	const auto Registration = Mod::Distribution::Registrations.FindRef(Type);
	if (Registration && Registration->bBlueprint)
	{
		Mod::Distribution::UnregisterProviderFactory(Type);
	}
}

IMPLEMENT_MODULE(Mod::Distribution::FModDistributionModule, ModDistribution)
