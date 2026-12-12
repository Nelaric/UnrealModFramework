// Copyright (c) 2026 Nelaric Contributors
/** @file ModProviderLibrary.cpp
 * @brief Bridges asynchronous Blueprint events to the native registry without retaining player controllers.
 */
#include "ModProviderLibrary.h"

#include "Engine/LocalPlayer.h"
#include "GameFramework/PlayerController.h"
#include "Misc/ConfigCacheIni.h"
#include "ModSessionState.h"
#include "UObject/StrongObjectPtr.h"

namespace Mod::Distribution::Private
{
static bool ResolveController(APlayerController* Controller, ULocalPlayer*& Player)
{
	Player = IsValid(Controller) ? Controller->GetLocalPlayer() : nullptr;
	return !Controller || IsValid(Player);
}

static bool BlueprintContext(const FProviderContext& Context, FModProviderBlueprintContext& Out)
{
	if (!GetProviderSettings(Context.Provider, Out.Settings))
	{
		return false;
	}
	Out.AccountId = Context.AccountId;
	Out.AccessToken = Context.AccessToken;
	Out.LocalUserIndex = Context.LocalUserIndex;
	return true;
}

/// A shared Blueprint event receives a distinct reply object for every native call.
class FBlueprintProvider final : public IProvider
{
public:
	FBlueprintProvider(const TArray<EModProviderOperation>& InOperations, const FModBlueprintProviderHandler& InHandler)
	    : Operations(InOperations), Handler(InHandler)
	{
	}

	explicit FBlueprintProvider(UModDistributionProvider* Instance) : Operations(Instance->Operations), Object(Instance)
	{
		Handler.BindDynamic(Instance, &UModDistributionProvider::ExecuteRequest);
	}

	bool Supports(EModProviderOperation Operation) const override
	{
		return Handler.IsBound() && Operations.Contains(Operation);
	}

	TFunction<void()> Execute(const FProviderContext& Context, const FModProviderRequest& Request, FProgress Progress,
	                          FComplete Complete) override
	{
		FModProviderBlueprintContext Inputs;
		if (!Handler.IsBound() || !BlueprintContext(Context, Inputs))
		{
			Complete(Failure(TEXT("Unavailable"), TEXT("The Blueprint provider is no longer available.")));
			return {};
		}

		UModProviderReply* Reply = NewObject<UModProviderReply>();
		TFunction<void()> Cancel = Reply->Open(
		    MoveTemp(Progress),
		    [Done = MoveTemp(Complete)](FModProviderCredentials, FModProviderResult Result)
		    {
			    Done(MoveTemp(Result));
		    },
		    false);
		Handler.Execute(Inputs, Request, Reply);
		return Cancel;
	}

private:
	TArray<EModProviderOperation> Operations;
	FModBlueprintProviderHandler Handler;
	TStrongObjectPtr<UModDistributionProvider> Object;
};

static FSessionService LoginService(FModBlueprintLoginHandler Handler)
{
	if (!Handler.IsBound())
	{
		return {};
	}
	return [Handler](ULocalPlayer*, const FProviderContext& Context, bool bInteractive,
	                 FSessionComplete Complete) -> TFunction<void()>
	{
		FModProviderBlueprintContext Inputs;
		if (!Handler.IsBound() || !BlueprintContext(Context, Inputs))
		{
			Complete({}, Failure(TEXT("LoginRequired"), TEXT("The Blueprint login service is no longer available.")));
			return {};
		}

		UModProviderReply* Reply = NewObject<UModProviderReply>();
		TFunction<void()> Cancel = Reply->Open({}, MoveTemp(Complete), true);
		Handler.Execute(Inputs, bInteractive, Reply);
		return Cancel;
	};
}
} // namespace Mod::Distribution::Private

TFunction<void()> UModProviderReply::Open(Mod::Distribution::FProgress Progress,
                                         Mod::Distribution::FSessionComplete CompleteCallback, bool bForLogin)
{
	ProgressCallback = MoveTemp(Progress);
	Response = MoveTemp(CompleteCallback);
	bLogin = bForLogin;

	// The native dispatcher owns this action even if its caller discards the public cancellation handle.
	return [Reply = TStrongObjectPtr<UModProviderReply>(this)]()
	{
		if (IsValid(Reply.Get()) && Reply->Response)
		{
			Reply->Response = nullptr;
			Reply->OnCancelled.Broadcast();
		}
	};
}

void UModProviderReply::ReportProgress(int64 Transferred, int64 Total)
{
	if (Response && ProgressCallback)
	{
		ProgressCallback(Transferred, Total);
	}
}

void UModProviderReply::Complete(const FModProviderResult& Result)
{
	if (Response)
	{
		Mod::Distribution::FSessionComplete Deliver = MoveTemp(Response);
		Deliver({}, Result);
	}
}

void UModProviderReply::CompleteLogin(const FModProviderCredentials& Credentials)
{
	if (bLogin && Response)
	{
		Mod::Distribution::FSessionComplete Deliver = MoveTemp(Response);
		FModProviderResult Result;
		Result.bSuccess = true;
		Deliver(Credentials, MoveTemp(Result));
	}
}

FModDistributionSettings UModProviderLibrary::GetModDistributionSettings()
{
	return Mod::Distribution::GetSettings();
}

TArray<FName> UModProviderLibrary::GetEnabledModProviders()
{
	return Mod::Distribution::GetEnabledProviders();
}

bool UModProviderLibrary::GetModProviderSettings(FName Provider, FModProviderSettings& Settings)
{
	return Mod::Distribution::GetProviderSettings(Provider, Settings);
}

bool UModProviderLibrary::SupportsModProviderOperation(FName Provider, EModProviderOperation Operation)
{
	return Mod::Distribution::Supports(Provider, Operation);
}

bool UModProviderLibrary::RegisterBlueprintModProvider(FName Type, const TArray<EModProviderOperation>& Operations,
                                                       FModBlueprintProviderHandler Handler)
{
	if (!Handler.IsBound() || Operations.IsEmpty())
	{
		return false;
	}
	return RegisterBlueprintFactory(Type,
	                                [Operations, Handler](FName)
	                                {
		                                return MakeShared<Mod::Distribution::Private::FBlueprintProvider>(Operations,
		                                                                                                   Handler);
	                                });
}

bool UModProviderLibrary::SetModProviderLoginService(APlayerController* Controller, FName Provider,
                                                    FModBlueprintLoginHandler Handler)
{
	ULocalPlayer* Player;
	return Mod::Distribution::Private::ResolveController(Controller, Player) &&
	       Mod::Distribution::SetSessionService(Player, Provider, Mod::Distribution::Private::LoginService(Handler));
}

bool UModProviderLibrary::SetModProviderSession(APlayerController* Controller, FName Provider,
                                               const FModProviderCredentials& Credentials)
{
	ULocalPlayer* Player;
	return Mod::Distribution::Private::ResolveController(Controller, Player) &&
	       Mod::Distribution::SetSession(Player, Provider, Credentials);
}

bool UModProviderLibrary::ClearModProviderSession(APlayerController* Controller, FName Provider)
{
	ULocalPlayer* Player;
	return Mod::Distribution::Private::ResolveController(Controller, Player) &&
	       Mod::Distribution::ClearSession(Player, Provider);
}

bool UModProviderLibrary::GetModProviderSession(APlayerController* Controller, FName Provider,
                                               FModProviderSession& Session)
{
	ULocalPlayer* Player;
	if (!Mod::Distribution::Private::ResolveController(Controller, Player))
	{
		Session = {};
		return false;
	}
	return Mod::Distribution::GetSession(Player, Provider, Session);
}

void UModDistributionProvider::ExecuteRequest_Implementation(const FModProviderBlueprintContext&,
                                                            const FModProviderRequest&, UModProviderReply* Reply)
{
	Reply->Complete(Mod::Distribution::Private::Failure(TEXT("Unsupported"),
	    TEXT("The configured provider does not implement this operation.")));
}

TSharedPtr<Mod::Distribution::IProvider> UModDistributionProvider::CreateAdapter(FName Instance)
{
	FModProviderSettings Settings;
	FString ClassPath;
	if (!Mod::Distribution::GetProviderSettings(Instance, Settings) ||
	    !GConfig->GetString(*Settings.Section, TEXT("ProviderClass"), ClassPath, GGameIni) || ClassPath.IsEmpty())
	{
		return {};
	}
	UClass* Implementation = LoadClass<UModDistributionProvider>(nullptr, *ClassPath);
	if (!Implementation || Implementation->HasAnyClassFlags(CLASS_Abstract | CLASS_Deprecated | CLASS_NewerVersionExists))
	{
		return {};
	}
	return MakeShared<Mod::Distribution::Private::FBlueprintProvider>(
	    NewObject<UModDistributionProvider>(GetTransientPackage(), Implementation));
}
