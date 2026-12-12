// Copyright (c) 2026 Nelaric Contributors
#include "ModAPIHostSubsystem.h"

#include "Engine/GameInstance.h"
#include "Engine/LocalPlayer.h"
#include "Engine/World.h"
#include "Misc/ConfigCacheIni.h"
#include "ModGameConfig.h"
#include "ModAPIHost.h"
#include "ModAPINative.h"
#include "ModExtensionSubsystem.h"
#include "ModExtensionWorld.h"
#include "ModGameInstanceSession.h"
#include "ModInstance.h"
#include "ModLoader.h"
#include "Modules/ModuleManager.h"
#include "UObject/UObjectGlobals.h"

DEFINE_LOG_CATEGORY_STATIC(LogModAPIHost, Log, All);

using namespace Mod::API;

bool UModAPIHostSubsystem::ValidateServiceOffers(const Mod::Loader::FMountedPackage& Package, FString& OutError)
{
	if (Package.Extensions.Provides.IsEmpty())
	{
		return true;
	}
	FRegistry Catalog;
	auto Types = FGeneratedHostRegistration::RegisterAll(Catalog);
	if (!Types.IsSuccess())
	{
		OutError = TEXT("Could not register the host service catalog.");
		return false;
	}
	for (const auto& Offer : Package.Extensions.Provides)
	{
		if (!Catalog.HasServiceType(Offer.TypeId, *Offer.Signature))
		{
			OutError = Package.ModId + TEXT(": incompatible World service type ") + Offer.TypeId.ToString();
			return false;
		}
	}
	return true;
}

TModResult<FCaller> UModAPIHostSubsystem::CreateModCaller(const FModExtensionWorld& World, const FString& ModId)
{
	if (!Registry || World.APIHostOwner.Get() != this || World.APIRegistry != Registry.Get())
	{
		return TModResult<FCaller>::Failure(EError::BindingExpired);
	}
	return Registry->CreateCallerWithPermissions(World.APIScope, World.GetGrantRestriction(ModId));
}

void UModAPIHostSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);

	Registry = MakeUnique<FRegistry>();
	auto Registered = FGeneratedHostRegistration::RegisterAll(*Registry);
	if (!Registered.IsSuccess())
	{
		UE_LOG(LogModAPIHost, Error, TEXT("Cannot register generated Mod APIs: %d"),
		       static_cast<int32>(Registered.GetError()));
		Registry.Reset();
		return;
	}
	Types = MoveTemp(Registered.GetValue());
	UE_LOG(LogModAPIHost, Verbose, TEXT("Registered %d generated Mod API types."), Types.Num());

	GetGameInstance()->OnLocalPlayerRemovedEvent.AddUObject(this, &UModAPIHostSubsystem::CloseLocalPlayer);
	FWorldDelegates::OnWorldCleanup.AddUObject(this, &UModAPIHostSubsystem::OnWorldCleanup);
	if (!IsRunningCommandlet() && GConfig &&
	    GConfig->GetBoolOrDefault(TEXT("ModLoader"), TEXT("bPrepareWorldAtStartup"), true, Mod::GameModIni()))
	{
		auto& Loader = Mod::Loader::IModLoaderModule::Get();
		LoadCompletionHandle = Loader.OnLoadCompleted().AddUObject(this, &UModAPIHostSubsystem::OnModLoadCompleted);
		const auto Progress = Loader.GetContentPreparationProgress();
		bAwaitingProfileSession = Progress.IsPending() && Progress.Origin == Mod::Loader::ELoadOrigin::Profile;
		if (Loader.HasCompletedStartup() && !Progress.IsSessionPending())
		{
			StartDefaultExtensionSession();
		}
	}
}

void UModAPIHostSubsystem::Deinitialize()
{
	if (auto* Loader = FModuleManager::GetModulePtr<Mod::Loader::IModLoaderModule>(TEXT("ModLoader")))
	{
		Loader->OnLoadCompleted().Remove(LoadCompletionHandle);
	}
	GetGameInstance()->OnLocalPlayerRemovedEvent.RemoveAll(this);
	FWorldDelegates::OnWorldCleanup.RemoveAll(this);
	// Closing callbacks may retire scopes. Iterate weak keys rather than the live registry.
	TArray<TWeakObjectPtr<UWorld>> ActiveWorlds;
	Worlds.GetKeys(ActiveWorlds);
	for (const auto& WeakWorld : ActiveWorlds)
	{
		if (auto* World = WeakWorld.Get())
		{
			if (auto* Extensions = World->GetSubsystem<UModExtensionSubsystem>())
			{
				Extensions->Stop();
			}
		}
	}
	SetWorldCallerPolicy({});
	for (const auto& Entry : Players)
	{
		ReleasePlayerScope(Entry.Key, Entry.Value);
	}
	Players.Reset();
	Worlds.Reset();
	if (!EndExtensionSession())
	{
		ExtensionSession.Reset();
	}
	Types.Reset();
	Registry.Reset();
	Super::Deinitialize();
}

TModResult<UModAPIHostSubsystem::FPlayerScope*> UModAPIHostSubsystem::OpenPlayerScope(ULocalPlayer* Player,
                                                                                      UWorld* World)
{
	if (auto* Existing = Players.Find(Player))
	{
		if (Existing->World.Get() == World)
		{
			return TModResult<FPlayerScope*>::Success(Existing);
		}
		CloseLocalPlayer(Player);
	}
	auto WorldScope = FindOrOpenWorldScope(World);
	if (!WorldScope.IsSuccess())
	{
		return TModResult<FPlayerScope*>::Failure(WorldScope.GetError());
	}
	auto Opened = Registry->OpenPlayerScope(Player, WorldScope.GetValue());
	if (!Opened.IsSuccess())
	{
		return TModResult<FPlayerScope*>::Failure(Opened.GetError());
	}
	auto& Entry = Players.Add(Player);
	Entry.World = World;
	Entry.Scope = MoveTemp(Opened.GetValue());
	// LIFETIME: A controller change invalidates every provider and caller
	// issued for the player's previous context.
	Entry.ControllerChanged = Player->OnPlayerControllerChanged().AddWeakLambda(this, [this, Player](APlayerController*)
	                                                                            { CloseLocalPlayer(Player); });
	return TModResult<FPlayerScope*>::Success(&Entry);
}

TModResult<FScope> UModAPIHostSubsystem::FindOrOpenWorldScope(UWorld* World)
{
	if (!IsInGameThread())
	{
		return TModResult<FScope>::Failure(EError::WrongThread);
	}
	if (!Registry)
	{
		return TModResult<FScope>::Failure(EError::NotRegistered);
	}
	if (!IsValid(World) || World->GetGameInstance() != GetGameInstance() || !World->IsGameWorld() ||
	    World->bIsTearingDown)
	{
		return TModResult<FScope>::Failure(EError::ScopeMismatch);
	}
	if (const auto* Existing = Worlds.Find(World))
	{
		return TModResult<FScope>::Success(*Existing);
	}
	auto Opened = Registry->OpenWorldScope(World);
	if (Opened.IsSuccess())
	{
		Worlds.Add(World, Opened.GetValue());
	}
	return Opened;
}

TModResult<FRegistration> UModAPIHostSubsystem::RegisterWorldProvider(FName TypeId, UObject* Instance)
{
	if (!IsInGameThread())
	{
		return TModResult<FRegistration>::Failure(EError::WrongThread);
	}
	auto Scope = FindOrOpenWorldScope(IsValid(Instance) ? Instance->GetWorld() : nullptr);
	return Scope.IsSuccess() ? Registry->RegisterProvider(TypeId, Scope.GetValue(), Instance)
	                         : TModResult<FRegistration>::Failure(Scope.GetError());
}

TModResult<FWorldCaller> UModAPIHostSubsystem::OpenWorldCaller(UWorld* World, FName TypeId, const TCHAR* Signature,
                                                               TSet<FName> Permissions)
{
	return OpenWorldCallerWithPermissions(World, TypeId, Signature, TOptional<TSet<FName>>(MoveTemp(Permissions)));
}

TModResult<FWorldCaller> UModAPIHostSubsystem::OpenWorldCallerWithPermissions(UWorld* World, FName TypeId,
                                                                              const TCHAR* Signature,
                                                                              TOptional<TSet<FName>> Permissions)
{
	using FResult = TModResult<FWorldCaller>;
	auto Scope = FindOrOpenWorldScope(World);
	if (!Scope.IsSuccess())
	{
		return FResult::Failure(Scope.GetError());
	}
	if (TypeId.IsNone() || !Signature || !*Signature)
	{
		return FResult::Failure(EError::InvalidArgument);
	}
	auto Caller = Registry->CreateCallerWithPermissions(Scope.GetValue(), MoveTemp(Permissions));
	if (!Caller.IsSuccess())
	{
		return FResult::Failure(Caller.GetError());
	}
	auto Binding = Registry->BindProvider(TypeId, Signature, Caller.GetValue());
	if (!Binding.IsSuccess())
	{
		Registry->RevokeCaller(Caller.GetValue());
		return FResult::Failure(Binding.GetError());
	}
	auto Native = FNativeAccess::Open(*Registry, Caller.GetValue());
	if (!Native.IsSuccess())
	{
		Registry->RevokeCaller(Caller.GetValue());
		return FResult::Failure(Native.GetError());
	}
	auto Object = FNativeAccess::Publish(Native.GetValue().Context, MoveTemp(Binding.GetValue()));
	if (!Object.IsSuccess())
	{
		Registry->RevokeCaller(Caller.GetValue());
		return FResult::Failure(Object.GetError());
	}
	return FResult::Success({MoveTemp(Caller.GetValue()), Native.GetValue(), Object.GetValue()});
}

void UModAPIHostSubsystem::SetWorldCallerPolicy(FAuthorizeWorldCaller Policy)
{
	check(IsInGameThread());
	for (const auto& Mod : ModCallers)
	{
		for (const auto& Entry : Mod.Value)
		{
			RevokeCaller(Entry.Value.Caller);
		}
	}
	ModCallers.Reset();
	WorldCallerPolicy.Reset();
	if (Policy.IsBound())
	{
		WorldCallerPolicy = MakeShared<FAuthorizeWorldCaller>(MoveTemp(Policy));
	}
}

TModResult<FWorldCaller> UModAPIHostSubsystem::AuthorizeWorldCaller(UModInstance& Mod, FName TypeId,
                                                                    const TCHAR* Signature)
{
	using FResult = TModResult<FWorldCaller>;
	if (!IsInGameThread())
	{
		return FResult::Failure(EError::WrongThread);
	}
	const auto Policy = WorldCallerPolicy;
	if (!IsValid(&Mod) || Mod.GetOuter() != GetGameInstance() || Mod.GetModId().IsEmpty() || TypeId.IsNone() ||
	    !Signature || !*Signature)
	{
		return FResult::Failure(EError::PermissionDenied);
	}
	UWorld* World = Mod.GetWorld();
	TOptional<TSet<FName>> Permissions;
	if (!Policy)
	{
		const auto* Extensions = World ? World->GetSubsystem<UModExtensionSubsystem>() : nullptr;
		if (!Extensions || !Extensions->GetCallerGrants(Mod, Permissions))
		{
			return FResult::Failure(EError::PermissionDenied);
		}
	}
	const TWeakObjectPtr<UModInstance> Key(&Mod);
	const FWorldProviderKey ProviderKey(World, TypeId);
	if (auto* Existing = ModCallers.Find(Key))
	{
		if (const auto* Caller = Existing->Find(ProviderKey))
		{
			auto Binding = FNativeAccess::ResolveObject(Caller->Native.Context, Caller->Object, TypeId, Signature);
			if (Binding.IsSuccess())
			{
				return FResult::Success(*Caller);
			}
			if (Binding.GetError() == EError::SignatureMismatch)
			{
				return FResult::Failure(EError::SignatureMismatch);
			}
			RevokeCaller(Caller->Caller);
			Existing->Remove(ProviderKey);
		}
	}
	if (Policy)
	{
		auto Grant = Policy->Execute(Mod, TypeId);
		if (!Grant.IsSuccess())
		{
			return FResult::Failure(Grant.GetError());
		}
		World = Grant.GetValue().World;
		Permissions.Emplace(MoveTemp(Grant.GetValue().Permissions));
	}
	// SECURITY: The policy delegate can reenter and change authorization.
	// Recheck both the policy and caller before issuing new tokens.
	if (Policy != WorldCallerPolicy || !IsValid(&Mod) || Mod.GetModId().IsEmpty())
	{
		return FResult::Failure(EError::BindingExpired);
	}
	if (World != Mod.GetWorld() || ProviderKey.Key != World)
	{
		return FResult::Failure(EError::ScopeMismatch);
	}
	auto Result = OpenWorldCallerWithPermissions(World, TypeId, Signature, MoveTemp(Permissions));
	if (Result.IsSuccess())
	{
		auto& Callers = ModCallers.FindOrAdd(Key);
		if (const auto* Previous = Callers.Find(ProviderKey))
		{
			RevokeCaller(Previous->Caller);
		}
		Callers.Add(ProviderKey, Result.GetValue());
	}
	return Result;
}

void UModAPIHostSubsystem::RevokeModCallers(UModInstance& Mod, const UWorld* World)
{
	check(IsInGameThread());
	if (auto* Callers = ModCallers.Find(&Mod))
	{
		for (auto Entry = Callers->CreateIterator(); Entry; ++Entry)
		{
			if (!World || Entry.Key().Key == World)
			{
				RevokeCaller(Entry.Value().Caller);
				Entry.RemoveCurrent();
			}
		}
		if (Callers->IsEmpty())
		{
			ModCallers.Remove(&Mod);
		}
	}
}

TModResult<FLocalPlayerCaller> UModAPIHostSubsystem::OpenLocalPlayer(ULocalPlayer* Player, FName TypeId,
                                                                     const TCHAR* Signature, TSet<FName> Permissions)
{
	return OpenLocalPlayerWithPermissions(Player, TypeId, Signature, TOptional<TSet<FName>>(MoveTemp(Permissions)));
}

TModResult<FLocalPlayerCaller> UModAPIHostSubsystem::OpenLocalPlayerWithPermissions(ULocalPlayer* Player, FName TypeId,
                                                                                    const TCHAR* Signature,
                                                                                    TOptional<TSet<FName>> Permissions)
{
	if (!IsInGameThread())
	{
		return TModResult<FLocalPlayerCaller>::Failure(EError::WrongThread);
	}
	if (!Registry)
	{
		return TModResult<FLocalPlayerCaller>::Failure(EError::NotRegistered);
	}
	if (TypeId.IsNone() || !Signature || !*Signature)
	{
		return TModResult<FLocalPlayerCaller>::Failure(EError::InvalidArgument);
	}
	UWorld* World = IsValid(Player) ? Player->GetWorld() : nullptr;
	if (!IsValid(World) || Player->GetGameInstance() != GetGameInstance() ||
	    !GetGameInstance()->GetLocalPlayers().Contains(Player))
	{
		return TModResult<FLocalPlayerCaller>::Failure(EError::ObjectUnavailable);
	}
	auto Opened = OpenPlayerScope(Player, World);
	if (!Opened.IsSuccess())
	{
		return TModResult<FLocalPlayerCaller>::Failure(Opened.GetError());
	}
	FPlayerScope& Entry = *Opened.GetValue();
	if (!Entry.Providers.Contains(TypeId))
	{
		auto Provider = Registry->RegisterLocalPlayerProvider(TypeId, Entry.Scope);
		if (!Provider.IsSuccess())
		{
			if (Entry.Providers.IsEmpty())
			{
				CloseLocalPlayer(Player);
			}
			return TModResult<FLocalPlayerCaller>::Failure(Provider.GetError());
		}
		Entry.Providers.Add(TypeId, MoveTemp(Provider.GetValue()));
	}
	auto Caller = Registry->CreateCallerWithPermissions(Entry.Scope, MoveTemp(Permissions));
	if (!Caller.IsSuccess())
	{
		return TModResult<FLocalPlayerCaller>::Failure(Caller.GetError());
	}
	auto Binding = Registry->BindProvider(TypeId, Signature, Caller.GetValue());
	if (!Binding.IsSuccess())
	{
		Registry->RevokeCaller(Caller.GetValue());
		return TModResult<FLocalPlayerCaller>::Failure(Binding.GetError());
	}
	auto Native = FNativeAccess::Open(*Registry, Caller.GetValue());
	if (!Native.IsSuccess())
	{
		Registry->RevokeCaller(Caller.GetValue());
		return TModResult<FLocalPlayerCaller>::Failure(Native.GetError());
	}
	return TModResult<FLocalPlayerCaller>::Success(
	    {MoveTemp(Caller.GetValue()), MoveTemp(Binding.GetValue()), Native.GetValue()});
}

TModResult<void> UModAPIHostSubsystem::RevokeCaller(const FCaller& Caller)
{
	if (!IsInGameThread())
	{
		return TModResult<void>::Failure(EError::WrongThread);
	}
	return Registry ? Registry->RevokeCaller(Caller) : TModResult<void>::Failure(EError::BindingExpired);
}

bool UModAPIHostSubsystem::StartExtensionSession(const Mod::Loader::FPackageSelection& Selection,
                                                 const TMap<FString, TSet<FName>>& Grants, FString& OutError)
{
	if (!IsInGameThread() || !Registry || !GetGameInstance())
	{
		OutError = TEXT("The GameInstance cannot start a Mod session.");
		return false;
	}
	if (ExtensionSession)
	{
		if (ExtensionSession->bReady)
		{
			return ExtensionSession->Matches(Selection, Grants, OutError);
		}
		OutError = ExtensionSession->StartupError.IsEmpty() ? TEXT("The GameInstance Mod session is still starting.")
		                                                    : ExtensionSession->StartupError;
		return false;
	}
	// Pinning the package set before its portable assets are ready would
	// freeze an empty selection and exclude the actual startup batch.
	if (Mod::Loader::IModLoaderModule::Get().GetContentPreparationProgress().IsSessionPending())
	{
		OutError = TEXT("The selected Mod assets are still being prepared.");
		return false;
	}
	const auto Session = MakeShared<FModExtensionSession>();
	ExtensionSession = Session;
	if (!Session->Start(*GetGameInstance(), *Registry, Selection, Grants, Session->StartupError))
	{
		OutError = Session->StartupError;
		Session->ReleaseInstances();
		return false;
	}
	Session->bReady = true;
	UE_LOG(LogModAPIHost, Display, TEXT("GameInstance Mod session is ready: %d selected packages."),
	       Session->Packages.Num());
	return true;
}

void UModAPIHostSubsystem::OnModLoadCompleted(Mod::Loader::ELoadOrigin Origin, const FString&,
                                              TConstArrayView<Mod::Loader::FLoadResult> Results)
{
	if (Origin == Mod::Loader::ELoadOrigin::Startup)
	{
		StartDefaultExtensionSession();
	}
	else if (Origin == Mod::Loader::ELoadOrigin::Profile && bAwaitingProfileSession &&
	         !Mod::Loader::IModLoaderModule::Get().GetContentPreparationProgress().IsSessionPending())
	{
		// Existing sessions are resumed by the profile coordinator with
		// their original grants. Only a newly attached instance starts here.
		bAwaitingProfileSession = false;
		if (!Results.ContainsByPredicate([](const auto& Result) { return !Result.IsSuccess(); }))
		{
			StartDefaultExtensionSession();
		}
	}
}

void UModAPIHostSubsystem::StartDefaultExtensionSession()
{
	if (!ExtensionSession)
	{
		FString Error;
		if (!StartExtensionSession({}, {}, Error))
		{
			UE_LOG(LogModAPIHost, Error, TEXT("Could not start the GameInstance Mod session: %s"), *Error);
		}
	}
}

bool UModAPIHostSubsystem::EndExtensionSession()
{
	if (!IsInGameThread() || (ExtensionSession && !ExtensionSession.IsUnique()))
	{
		return false;
	}
	if (const auto Session = ExtensionSession)
	{
		Session->bReady = false;
		Session->StartupError = TEXT("The GameInstance Mod session is closing.");
		Session->ReleaseInstances();
		ExtensionSession.Reset();
	}
	return true;
}

void UModAPIHostSubsystem::CloseLocalPlayer(ULocalPlayer* Player)
{
	if (const auto* Entry = Players.Find(Player))
	{
		ReleasePlayerScope(Player, *Entry);
		Players.Remove(Player);
	}
}

void UModAPIHostSubsystem::OnWorldCleanup(UWorld* World, bool, bool)
{
	if (World && Worlds.Contains(World))
	{
		if (auto* Extensions = World->GetSubsystem<UModExtensionSubsystem>())
		{
			Extensions->Stop();
		}
	}
	FScope WorldScope;
	if (Registry && Worlds.RemoveAndCopyValue(World, WorldScope))
	{
		Registry->CloseScope(WorldScope);
	}
	const TWeakObjectPtr<UWorld> WorldKey(World);
	for (auto It = Players.CreateIterator(); It; ++It)
	{
		if (It.Value().World.HasSameIndexAndSerialNumber(WorldKey))
		{
			ReleasePlayerScope(It.Key(), It.Value());
			It.RemoveCurrent();
		}
	}
}

void UModAPIHostSubsystem::ReleasePlayerScope(const TWeakObjectPtr<ULocalPlayer>& Player, const FPlayerScope& Entry)
{
	if (ULocalPlayer* LivePlayer = Player.Get())
	{
		LivePlayer->OnPlayerControllerChanged().Remove(Entry.ControllerChanged);
	}
	Registry->CloseScope(Entry.Scope);
}
