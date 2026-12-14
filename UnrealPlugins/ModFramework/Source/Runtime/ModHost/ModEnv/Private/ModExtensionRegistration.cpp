// Copyright (c) 2026 Nelaric Contributors
// Validates and publishes subscriptions owned by Mods in a World.
#include "ModExtensionSubsystem.h"

#include "Engine/World.h"
#include "ModEnvironmentHost.h"
#include "ModExtensionWorld.h"
#include "ModInstance.h"

using namespace Mod::Extension;
using Mod::API::EError;
using EPhase = FModExtensionWorld::EPhase;

namespace
{
bool IsModHandlerLive(const FHandler& Handler, const UWorld* World)
{
	UObject* Target = Handler.Target.Get();
	return Target && !Target->HasAnyFlags(RF_ClassDefaultObject | RF_ArchetypeObject) && Target->GetWorld() == World;
}

bool HasValidOrdering(const FHandler& Handler)
{
	return Handler.Order.Before.Num() <= 32 && Handler.Order.After.Num() <= 32 &&
	       !Handler.Order.Before.Contains(Handler.ModId) && !Handler.Order.After.Contains(Handler.ModId);
}

EOperation OperationsFor(EStage Stage)
{
	if (Stage == EStage::Pre)
	{
		return EOperation::ModifyInputs | EOperation::Cancel;
	}
	if (Stage == EStage::On)
	{
		return EOperation::Wrap | EOperation::Replace;
	}
	return Stage == EStage::Post ? EOperation::ModifyResult : EOperation::None;
}

} // namespace

bool Mod::Extension::SupportsStage(const FDefinition& Definition, EStage Stage)
{
	if (Definition.Kind == EKind::Event)
	{
		return Stage == EStage::Event;
	}
	return (Stage == EStage::Pre && Definition.bPre) || (Stage == EStage::Post && Definition.bPost) ||
	       (Stage == EStage::On && Definition.bOn);
}

// Each requested operation must be granted before stage and callback checks.
namespace
{
bool CanRegisterHandler(const FModExtensionWorld& WorldState, const UWorld& World, const FDefinition& Definition,
                        const FHandler& Handler)
{
	if (World.bIsTearingDown || !WorldState.HasGrant(Handler.ModId, Definition.Permission))
	{
		return false;
	}

	const TPair<EOperation, FName> PayloadGrants[] = {
	    {EOperation::ModifyInputs, Definition.ModifyInputsPermission},
	    {EOperation::Cancel, Definition.CancelPermission},
	    {EOperation::ModifyResult, Definition.ModifyResultPermission},
	};
	for (const auto& [Operation, Permission] : PayloadGrants)
	{
		if (EnumHasAnyFlags(Handler.Operations, Operation) && !WorldState.HasGrant(Handler.ModId, Permission))
		{
			return false;
		}
	}
	if ((EnumHasAnyFlags(Handler.Operations, EOperation::Wrap) &&
	     !WorldState.HasGrant(Handler.ModId, FName(Definition.Id.ToString() + TEXT(".Wrap")))) ||
	    (EnumHasAnyFlags(Handler.Operations, EOperation::Replace) &&
	     !WorldState.HasGrant(Handler.ModId, FName(Definition.Id.ToString() + TEXT(".Replace")))))
	{
		return false;
	}
	return EnumHasAllFlags(Definition.Operations & OperationsFor(Handler.Stage), Handler.Operations);
}

EError InstallPayloadProjection(FModExtensionWorld& WorldState, const FObjectKey& OwnerKey, const FPayloadType& Type,
                                FHandler& Handler)
{
	if (!WorldState.APIRegistry || Type.TypeId.IsNone() || Type.Signature.IsEmpty())
	{
		return EError::SignatureMismatch;
	}
	const auto Caller = WorldState.FindOrCreateAPICaller(OwnerKey, Handler.ModId);
	if (!Caller.IsSuccess())
	{
		return Caller.GetError();
	}
	Handler.Project = [WeakWorld = TWeakPtr<FModExtensionWorld>(WorldState.AsShared()), OwnerKey,
	                   Type](const FPayload& Value, const TSharedRef<const uint8>& Lifetime) -> TModResult<FPayload>
	{
		using FProjection = TModResult<FPayload>;
		const auto World = WeakWorld.Pin();
		if (!World || !World->HasCurrentAPIRegistry() || !World->Callers.Contains(OwnerKey))
		{
			return FProjection::Failure(EError::BindingExpired);
		}
		FPayload Projected = FPayload::FromObject(Value.GetObject());
		const auto* Object = Value.GetObject();
		if (!Object)
		{
			return Value.IsNullObject() ? FProjection::Success(MoveTemp(Projected))
			                            : FProjection::Failure(EError::ObjectUnavailable);
		}
		auto Binding = World->APIRegistry->BindPayload(World->Callers.FindChecked(OwnerKey),
		                                               *const_cast<UObject*>(Object), Type.TypeId, *Type.Signature);
		if (!Binding.IsSuccess())
		{
			return FProjection::Failure(Binding.GetError());
		}
		auto Borrow = Binding.GetValue().Borrow(Lifetime);
		if (!Borrow.IsSuccess())
		{
			return FProjection::Failure(Borrow.GetError());
		}
		Projected.SetView(MoveTemp(Borrow.GetValue()));
		return FProjection::Success(MoveTemp(Projected));
	};
	return EError::None;
}
} // namespace

TModResult<FSubscription> UModExtensionSubsystem::Register(UModInstance& Owner, FName Id, const FString& Signature,
                                                           FHandler Handler)
{
	return RegisterOwned(Owner, Id, Signature, MoveTemp(Handler));
}

TModResult<FSubscription> UModExtensionSubsystem::RegisterOwned(UObject& Owner, FName Id, const FString& Signature,
                                                                FHandler Handler)
{
	using FResult = TModResult<FSubscription>;
	if (!IsInGameThread())
	{
		return FResult::Failure(EError::WrongThread);
	}
	if (!State || (State->Phase != EPhase::Preparing && State->Phase != EPhase::Ready) || !State->Owns(Owner))
	{
		return FResult::Failure(EError::NotReady);
	}
	const FObjectKey OwnerKey(&Owner);
	const auto& Package = *State->Mods[State->Instances.FindChecked(OwnerKey)].Package;
	const auto Fail = [&](EError Error)
	{
		if (State->Phase == FModExtensionWorld::EPhase::Preparing)
		{
			State->RecordFirstRegistrationFailure(
			    [&]
			    {
				    return FString::Printf(TEXT("%s: extension registration failed for %s (%d)."), *Package.ModId,
				                           *Id.ToString(), static_cast<int32>(Error));
			    });
		}
		return FResult::Failure(Error);
	};
	const auto* PublishedDefinition = State->FindDefinition(Id);
	if (!PublishedDefinition)
	{
		return Fail(EError::NotRegistered);
	}
	const FDefinition& Definition = *PublishedDefinition;
	const bool bUsesManifestSignature = Signature.IsEmpty();
	if (!bUsesManifestSignature && Definition.Signature != Signature)
	{
		return Fail(EError::SignatureMismatch);
	}
	if (bUsesManifestSignature || State->FindReceiver(Owner))
	{
		const bool bDeclaredContract = Package.Extensions.Contracts.ContainsByPredicate(
		    [Id, &Definition](const auto& Contract)
		    { return Contract.Id == Id && Contract.Signature == Definition.Signature; });
		if (!bDeclaredContract)
		{
			return Fail(EError::SignatureMismatch);
		}
	}
	Handler.ModId = Package.ModId;
	Handler.Owner = &Owner;
	if (!CanRegisterHandler(*State, *GetWorld(), Definition, Handler))
	{
		return Fail(EError::PermissionDenied);
	}
	if (!SupportsStage(Definition, Handler.Stage) || Handler.Key.IsNone() || !HasValidOrdering(Handler) ||
	    !FMath::IsFinite(Handler.CancelValue) || !IsModHandlerLive(Handler, GetWorld()) ||
	    !Handler.UsesScalar(Definition.Scalar) || !Handler.HasCallback())
	{
		return Fail(EError::InvalidArgument);
	}
	if (Definition.Payload.IsObject())
	{
		const EError Error = InstallPayloadProjection(*State, OwnerKey, Definition.Payload, Handler);
		if (Error != EError::None)
		{
			return Fail(Error);
		}
	}
	const auto Added = State->FindChannel(Id)->Add(MoveTemp(Handler));
	if (!Added.IsSuccess())
	{
		return Fail(Added.GetError());
	}
	State->bSubscriptionsNeedPublishing = true;
	if (State->DispatchDepth == 0 && IsReady())
	{
		FString Error;
		if (!State->RefreshSnapshots(Error))
		{
			UE_LOG(LogModExtensionHost, Error, TEXT("%s"), *Error);
			return FResult::Failure(EError::Conflict);
		}
	}
	return FResult::Success({Id, State->WorldId, Added.GetValue()});
}

void UModExtensionSubsystem::Unregister(UModInstance& Owner, const FSubscription& Token)
{
	UnregisterOwned(Owner, Token, nullptr);
}

void UModExtensionSubsystem::UnregisterOwned(UObject& Owner, const FSubscription& Token, const UObject* Target)
{
	if (!IsInGameThread() || !State || State->WorldId != Token.Generation || !State->Owns(Owner) ||
	    (State->Phase != EPhase::Preparing && State->Phase != EPhase::Ready))
	{
		return;
	}
	if (const auto Channel = State->FindChannel(Token.Id))
	{
		Channel->Remove(Owner, Token.Serial, Target);
		State->bSubscriptionsNeedPublishing = true;
		if (State->DispatchDepth == 0 && IsReady())
		{
			FString Error;
			if (!State->RefreshSnapshots(Error))
			{
				UE_LOG(LogModExtensionHost, Error, TEXT("%s"), *Error);
			}
		}
	}
}

ESubscriptionStatus UModExtensionSubsystem::GetSubscriptionStatus(const UModInstance& Owner,
                                                                  const FSubscription& Token) const
{
	if (!IsInGameThread() || !State || State->WorldId != Token.Generation || !State->Owns(Owner))
	{
		return ESubscriptionStatus::Inactive;
	}
	const auto Channel = State->FindChannel(Token.Id);
	if (!Channel)
	{
		return ESubscriptionStatus::Inactive;
	}
	if (Channel->Contains(Owner, Token.Serial, true))
	{
		return ESubscriptionStatus::Active;
	}
	return Channel->Contains(Owner, Token.Serial, false) ? ESubscriptionStatus::Pending : ESubscriptionStatus::Inactive;
}
