// Copyright (c) 2026 Nelaric Contributors
#include "ModService.h"

#include "ConvenienceWorld.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "ModAPIHostSubsystem.h"
#include "ModExtensionSubsystem.h"
#include "ModInstance.h"
#include "ModLoader.h"

namespace Mod::Convenience
{
namespace
{
bool Active(const FProvider& Provider, UWorld* World)
{
	return Provider.Owner.IsValid() && Provider.Instance.IsValid() && Provider.Owner->GetWorld() == World &&
	       (!Provider.Instance->GetWorld() || Provider.Instance->GetWorld() == World);
}
} // namespace

bool Offer(UObject* Owner, UObject* Instance, FName Type, void* View)
{
	const auto State = StateFor(Owner);
	if (!State || !IsHost(Owner) || !IsHost(Instance) || !View ||
	    (Instance->GetWorld() && Instance->GetWorld() != State->World.Get()))
	{
		return false;
	}
	if (const auto* Prior = State->Providers.Find(Type); Prior && Active(*Prior, State->World.Get()))
	{
		if (Prior->Owner.Get() != Owner)
		{
			return false;
		}
		if (Prior->Instance.Get() == Instance)
		{
			return true;
		}
	}
	State->Providers.Add(Type, FProvider{Owner, Instance, View});
	// A notification may withdraw or replace the service or subscribe another listener.
	const auto Listeners = State->Listeners;
	for (const auto& Entry : Listeners)
	{
		const auto* Current = State->Providers.Find(Type);
		if (!Current || Current->View != View || !Active(*Current, State->World.Get()))
		{
			break;
		}
		if (Entry->Type == Type && Entry->Owner.IsValid() && State->Listeners.Contains(Entry))
		{
			Entry->Notify(*Entry->Owner.Get(), View);
		}
	}
	return true;
}

void* FindService(const UObject* Context, FName Type)
{
	const auto State = StateFor(Context);
	if (!State || !IsHost(Context))
	{
		return nullptr;
	}
	const FProvider* Provider = State->Providers.Find(Type);
	return Provider && Active(*Provider, State->World.Get()) ? Provider->View : nullptr;
}

bool Withdraw(UObject* Owner, FName Type)
{
	const auto State = StateFor(Owner);
	const FProvider* Provider = State ? State->Providers.Find(Type) : nullptr;
	return Provider && Provider->Owner.Get() == Owner && State->Providers.Remove(Type) > 0;
}

bool Listen(UObject* Owner, FName Type, TFunction<void(UObject&, void*)> Callback)
{
	const auto State = StateFor(Owner);
	if (!State || !IsHost(Owner))
	{
		return false;
	}
	State->Listeners.RemoveAllSwap([Owner, Type](const auto& Listener)
	                               { return Listener->Owner.Get() == Owner && Listener->Type == Type; });
	auto Entry = MakeShared<FSubscription>();
	Entry->Owner = Owner;
	Entry->Type = Type;
	Entry->Notify = MoveTemp(Callback);
	State->Listeners.Add(Entry);
	if (void* Existing = FindService(Owner, Type))
	{
		Entry->Notify(*Owner, Existing);
	}
	return true;
}

struct FServiceCaller
{
	TWeakObjectPtr<UModAPIHostSubsystem> Host;
	API::FCaller Token;

	~FServiceCaller()
	{
		if (Host.IsValid() && Host->GetRegistry())
		{
			Host->GetRegistry()->RevokeCaller(Token);
		}
	}
};

namespace
{
UModAPIHostSubsystem* HostFor(UWorld* World)
{
	auto* Game = World ? World->GetGameInstance() : nullptr;
	return Game ? Game->GetSubsystem<UModAPIHostSubsystem>() : nullptr;
}

const Loader::FServiceOffer* FindOffer(const Loader::FMountedPackage& Package, FName Service,
                                       const FPublishedService& Provider)
{
	return Package.Extensions.Provides.FindByPredicate(
	    [&](const auto& Offer)
	    {
		    return Offer.Id == Service && Offer.TypeId == Provider.Type && Offer.Signature == Provider.Signature &&
		           Offer.Patch.IsNone() && !Offer.Interface && !Offer.bGameInstance;
	    });
}

bool Activate(FWorldState& State, FName Id, FPublishedService& Provider)
{
	auto* World = State.World.Get();
	auto* Host = HostFor(World);
	auto* Extensions = World ? World->GetSubsystem<UModExtensionSubsystem>() : nullptr;
	if (!Host || !Host->GetRegistry() || !Extensions || !Extensions->IsReady() ||
	    !Extensions->GetPackageRevisions().Contains(Provider.ModId))
	{
		return false;
	}
	const auto Package = Loader::IModLoaderModule::Get().PinMountedPackage(Provider.ModId);
	if (!Package || !FindOffer(*Package, Id, Provider))
	{
		return false;
	}
	auto Scope = Host->FindOrOpenWorldScope(World);
	if (!Scope.IsSuccess())
	{
		return false;
	}
	auto Result = Host->GetRegistry()->RegisterService(Id, Provider.Type, *Provider.Signature, Scope.GetValue(),
	                                                   Provider.Instance.Get());
	if (!Result.IsSuccess())
	{
		return false;
	}
	Provider.Registration = MakeShared<API::FRegistration>(MoveTemp(Result.GetValue()));
	return true;
}
} // namespace

void FWorldState::UpdateServices()
{
	for (auto It = Callers.CreateIterator(); It; ++It)
	{
		if (!It.Key().IsValid() || It.Key()->GetWorld() != World.Get())
		{
			It.RemoveCurrent();
		}
	}
	TArray<FName> Pending;
	for (auto It = Published.CreateIterator(); It; ++It)
	{
		const auto& Entry = *It.Value();
		if (!Entry.Owner.IsValid() || !Entry.Instance.IsValid() || Entry.Owner->GetWorld() != World.Get())
		{
			It.RemoveCurrent();
		}
		else if (!Entry.Registration)
		{
			Pending.Add(It.Key());
		}
	}
	for (FName Id : Pending)
	{
		if (auto Entry = Published.FindRef(Id))
		{
			Activate(*this, Id, *Entry);
		}
	}
}

bool Publish(UModInstance* Owner, FName Service, UObject* Instance, FName Type, const TCHAR* Signature)
{
	auto State = StateFor(Owner);
	if (!State || !IsValid(Instance) || Service.IsNone() || Owner->GetModId().IsEmpty() ||
	    Instance->GetWorld() != State->World.Get())
	{
		return false;
	}
	if (const auto Previous = State->Published.FindRef(Service); Previous && Previous->Owner.IsValid())
	{
		if (Previous->Owner.Get() != Owner)
		{
			return false;
		}
		if (Previous->Instance.Get() == Instance && Previous->Type == Type)
		{
			return true;
		}
	}
	auto Entry = MakeShared<FPublishedService>();
	Entry->Owner = Owner;
	Entry->Instance = Instance;
	Entry->ModId = Owner->GetModId();
	Entry->Type = Type;
	Entry->Signature = Signature;
	const auto Package = Loader::IModLoaderModule::Get().PinMountedPackage(Entry->ModId);
	if (!Package || !FindOffer(*Package, Service, *Entry))
	{
		return false;
	}
	State->Published.Add(Service, Entry);
	if (State->bReady)
	{
		Activate(*State, Service, *Entry);
	}
	return true;
}

TModResult<API::FObjectBinding> BindPublished(UModInstance* Consumer, FName Service, FName Type, const TCHAR* Signature)
{
	using Result = TModResult<API::FObjectBinding>;
	UWorld* World = IsInGameThread() && IsValid(Consumer) ? Consumer->GetWorld() : nullptr;
	auto* Extensions = World ? World->GetSubsystem<UModExtensionSubsystem>() : nullptr;
	if (!Extensions)
	{
		return Result::Failure(API::EError::NotReady);
	}
	auto Existing = Extensions->Bind(*Consumer, Service, Type, Signature);
	if (Existing.IsSuccess() || Existing.GetError() != API::EError::NotRegistered || !Extensions->IsReady())
	{
		return Existing;
	}
	auto State = StateFor(Consumer);
	const auto Provider = State ? State->Published.FindRef(Service) : nullptr;
	auto* Host = HostFor(World);
	if (!Provider || !Provider->Owner.IsValid() || !Provider->Instance.IsValid() || !Host || !Host->GetRegistry() ||
	    !Extensions->GetPackageRevisions().Contains(Consumer->GetModId()))
	{
		return Existing;
	}
	auto& Module = Loader::IModLoaderModule::Get();
	const auto Source = Module.PinMountedPackage(Provider->ModId);
	const auto Target = Module.PinMountedPackage(Consumer->GetModId());
	const auto* Offer = Source ? FindOffer(*Source, Service, *Provider) : nullptr;
	if (!Offer || !Target || Provider->Type != Type || Provider->Signature != Signature ||
	    !Target->Extensions.Services.ContainsByPredicate(
	        [&](const auto& Need)
	        {
		        return Need.Id == Service && Need.TypeId == Type && Need.Provider == Provider->ModId &&
		               Need.Signature == Signature && Need.Versions.Contains(Offer->Version) && !Need.bGameInstance &&
		               !Need.Interface;
	        }))
	{
		return Result::Failure(API::EError::SignatureMismatch);
	}
	const auto& Grants = Target->Extensions.RequiredGrants;
	if (!Offer->Permission.IsNone() && !Grants.Contains(Offer->Permission))
	{
		return Result::Failure(API::EError::PermissionDenied);
	}
	if (!Provider->Registration && !Activate(*State, Service, *Provider))
	{
		return Result::Failure(API::EError::NotReady);
	}
	auto Caller = State->Callers.FindRef(Consumer);
	if (!Caller)
	{
		auto Scope = Host->FindOrOpenWorldScope(World);
		if (!Scope.IsSuccess())
		{
			return Result::Failure(Scope.GetError());
		}
		auto Token = Host->GetRegistry()->CreateCaller(Scope.GetValue(), Grants);
		if (!Token.IsSuccess())
		{
			return Result::Failure(Token.GetError());
		}
		Caller = MakeShared<FServiceCaller>();
		Caller->Host = Host;
		Caller->Token = MoveTemp(Token.GetValue());
		State->Callers.Add(Consumer, Caller);
	}
	return Host->GetRegistry()->BindService(Service, Type, Signature, Caller->Token);
}
} // namespace Mod::Convenience

bool Mod::RemoveService(UModInstance* Owner, FName Service)
{
	auto State = Convenience::StateFor(Owner);
	const auto Provider = State ? State->Published.FindRef(Service) : nullptr;
	return Provider && Provider->Owner.Get() == Owner && State->Published.Remove(Service) > 0;
}
