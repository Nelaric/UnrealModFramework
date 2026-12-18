// Copyright (c) 2026 Nelaric Contributors
// Registers and resolves World services against each Mod's declared dependencies.
#include "ModExtensionSubsystem.h"
#include "ModGameInstanceSession.h"
#include "ModServiceDirectory.h"

#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "ModExtensionWorld.h"
#include "ModInstance.h"

using namespace Mod::Extension;
using Mod::API::EError;
using Mod::Loader::FServiceDependency;
using Mod::Loader::FServiceOffer;
using EPhase = FModExtensionWorld::EPhase;

TModResult<void> UModExtensionSubsystem::Provide(UModInstance& Owner, const FService& Service, UObject* Instance)
{
	using FResult = TModResult<void>;
	if (!IsInGameThread())
	{
		return FResult::Failure(EError::WrongThread);
	}
	if (!State || !State->APIRegistry || State->Phase != EPhase::Preparing || State->bBindingServices ||
	    !State->Owns(Owner))
	{
		return FResult::Failure(EError::NotReady);
	}
	const FString ModId = Owner.GetModId();
	const auto Fail = [&](EError Error)
	{
		// The registry can reenter while checking the target. Report the
		// registration failure before the outer frame observes shutdown.
		State->RecordFirstRegistrationFailure(
		    [&]
		    {
			    return FString::Printf(TEXT("%s: could not provide service %s (%d)."), *ModId, *Service.Id.ToString(),
			                           static_cast<int32>(Error));
		    });
		return FResult::Failure(Error);
	};
	if (Service.Id.IsNone() || Service.TypeId.IsNone() || Service.Signature.IsEmpty() ||
	    !Mod::Loader::FVersionRange{}.Contains(Service.Version) || !IsValid(Instance))
	{
		return Fail(EError::InvalidArgument);
	}
	const auto& OwnerPackage = *State->Mods[State->Instances.FindChecked(FObjectKey(&Owner))].Package;
	const auto& Manifest = OwnerPackage.Extensions;
	const bool bDeclaredInstanceService = Manifest.Provides.ContainsByPredicate(
	    [&Service](const FServiceOffer& Offer)
	    {
		    return Offer.Id == Service.Id && Offer.TypeId == Service.TypeId && Offer.Signature == Service.Signature &&
		           Offer.Version == Service.Version && Offer.Permission == Service.Permission && Offer.Patch.IsNone() &&
		           !Offer.Interface;
	    });
	if (!bDeclaredInstanceService)
	{
		return Fail(EError::SignatureMismatch);
	}
	if (!State->HasGrant(ModId, Service.Permission))
	{
		return Fail(EError::PermissionDenied);
	}
	if (State->Services.Contains(Service.Id))
	{
		return Fail(EError::Conflict);
	}
	auto Registration = State->APIRegistry->RegisterService(Service.Id, Service.TypeId, *Service.Signature,
	                                                        State->APIScope, Instance, State);
	if (!Registration.IsSuccess())
	{
		return Fail(Registration.GetError());
	}
	const auto Handle = FServiceDirectory::NewHandle();
	if (!Handle.Value)
	{
		return Fail(EError::NotReady);
	}
	auto& Provider = State->Services.Add(Service.Id);
	Provider.Handle = Handle;
	Provider.Owner = &Owner;
	Provider.ModId = ModId;
	Provider.Definition = Service;
	Provider.Registration = MoveTemp(Registration.GetValue());
	Provider.Target.Reset(Instance);
	return FResult::Success();
}

void UModExtensionSubsystem::Withdraw(UModInstance& Owner, FName Id)
{
	if (!IsInGameThread() || !State || !State->Owns(Owner))
	{
		return;
	}
	const auto WorldState = State;
	if (const auto* Provider = WorldState->Services.Find(Id); Provider && Provider->Owner.Get() == &Owner)
	{
		WorldState->Services.Remove(Id);
		FString Error;
		if (WorldState->Phase == EPhase::Ready && !WorldState->ValidateServices(Error))
		{
			WorldState->Fail(EError::BindingExpired, MoveTemp(Error));
		}
	}
}

TModResult<Mod::API::FObjectBinding> UModExtensionSubsystem::Bind(UModInstance& Consumer, FName Id, FName TypeId,
                                                                  const TCHAR* Signature)
{
	using FResult = TModResult<Mod::API::FObjectBinding>;
	if (!IsInGameThread())
	{
		return FResult::Failure(EError::WrongThread);
	}
	if (!State || !State->APIRegistry || !Signature)
	{
		return FResult::Failure(EError::NotReady);
	}
	const bool bBindingAllowed = State->Phase == EPhase::Ready || State->bBindingServices ||
	                             (State->CleanupOwner && State->CleanupOwner.GetValue() == FObjectKey(&Consumer));
	if (!bBindingAllowed || !State->Owns(Consumer))
	{
		return FResult::Failure(EError::NotReady);
	}

	const auto& ConsumerPackage = *State->Mods[State->Instances.FindChecked(FObjectKey(&Consumer))].Package;
	const auto* Dependency = ConsumerPackage.Extensions.Services.FindByPredicate([Id](const FServiceDependency& Need)
	                                                                             { return Need.Id == Id; });
	const auto* Provider = State->Services.Find(Id);
	if (!Dependency || !Provider || Provider->ModId != Dependency->Provider || !Provider->HasRegistrationOwner())
	{
		return FResult::Failure(EError::NotRegistered);
	}

	const auto& PublishedContract = Provider->Definition;
	if (Dependency->TypeId != TypeId || Dependency->Signature != Signature || PublishedContract.TypeId != TypeId ||
	    PublishedContract.Signature != Signature || !Dependency->Versions.Contains(PublishedContract.Version))
	{
		return FResult::Failure(EError::SignatureMismatch);
	}
	if (!State->HasGrant(ConsumerPackage.ModId, PublishedContract.Permission))
	{
		return FResult::Failure(EError::PermissionDenied);
	}
	const auto Caller = State->FindOrCreateAPICaller(FObjectKey(&Consumer), ConsumerPackage.ModId);
	if (!Caller.IsSuccess())
	{
		return FResult::Failure(Caller.GetError());
	}
	return State->APIRegistry->BindService(Id, TypeId, Signature, *Caller.GetValue());
}

bool UModExtensionSubsystem::AcquireNativeService(UModInstance& Consumer, FName Id, FName TypeId,
                                                  const TCHAR* Signature, uint64& OutContext, uint64& OutObject)
{
	auto Binding = Bind(Consumer, Id, TypeId, Signature);
	if (!Binding.IsSuccess())
	{
		return false;
	}
	const FObjectKey Key(&Consumer);
	auto* Context = State->NativeCallers.Find(Key);
	if (!Context)
	{
		const auto Open = Mod::API::FNativeAccess::Open(*State->APIRegistry, State->Callers.FindChecked(Key));
		if (!Open.IsSuccess())
		{
			return false;
		}
		Context = &State->NativeCallers.Add(Key, Open.GetValue());
	}
	auto Object = Mod::API::FNativeAccess::Publish(Context->Context, MoveTemp(Binding.GetValue()));
	if (!Object.IsSuccess())
	{
		return false;
	}
	OutContext = Context->Context;
	OutObject = Object.GetValue();
	return true;
}

bool FModExtensionWorld::ValidateServices(FString& Error, EServiceCheck Check) const
{
	for (const FMod& Mod : Mods)
	{
		for (const auto& Dependency : Mod.Package->Extensions.Services)
		{
			if (!Dependency.bRequired)
			{
				continue;
			}
			const bool bRequirePatchProviders =
			    Check == EServiceCheck::AfterPatches && World.IsValid() && World->GetNetMode() != NM_Client;
			if (!bRequirePatchProviders && IsPatchService(Dependency))
			{
				continue;
			}
			if (!IsServiceAvailable(Dependency, Mod.Package->ModId))
			{
				Error = Mod.Package->ModId + TEXT(": incompatible, unauthorized or missing service ") +
				        Dependency.Id.ToString();
				return false;
			}
		}
	}
	return true;
}

bool FModExtensionWorld::IsServiceAvailable(const FServiceDependency& Dependency, const FString& Consumer) const
{
	// The provider selects its implementation, independently of how the consumer imported the type.
	if (Session && Session->Services && Session->Services->Available(Dependency, Consumer, WorldId))
	{
		return true;
	}
	if (Dependency.bGameInstance)
	{
		return false;
	}
	const auto* Provider = Services.Find(Dependency.Id);
	if (!Provider || !Provider->HasRegistrationOwner() || !IsValid(Provider->Target.Get()))
	{
		return false;
	}
	const auto& PublishedContract = Provider->Definition;
	if (Provider->ModId != Dependency.Provider || PublishedContract.TypeId != Dependency.TypeId ||
	    PublishedContract.Signature != Dependency.Signature ||
	    !Dependency.Versions.Contains(PublishedContract.Version) || !HasGrant(Consumer, PublishedContract.Permission))
	{
		return false;
	}
	const auto* Actor = Cast<AActor>(Provider->Target.Get());
	return !Actor || !Actor->IsActorBeingDestroyed();
}

bool FModExtensionWorld::IsPatchService(const FServiceDependency& Need) const
{
	for (const auto& Mod : Mods)
	{
		if (Mod.Package->ModId == Need.Provider)
		{
			return Mod.Package->Extensions.Provides.ContainsByPredicate(
			    [&Need](const auto& Offer) { return Offer.Id == Need.Id && !Offer.Patch.IsNone(); });
		}
	}
	return false;
}
