// Copyright (c) 2026 Nelaric Contributors
#include "ModExtensionSubsystem.h"

#include "Engine/LocalPlayer.h"
#include "Engine/World.h"
#include "ModAPIHostSubsystem.h"
#include "ModAPINative.h"
#include "ModExecutorModules.h"
#include "ModBehavior.h"
#include "ModExtensionLibrary.h"
#include "ModExtensionWorld.h"
#include "ModEnvironmentObjects.h"
#include "Templates/Function.h"
#include "Templates/UnrealTemplate.h"
#include "UObject/Class.h"

using namespace Mod::Extension;
using Mod::API::EError;
using Mod::API::FNativeAccess;

namespace
{
bool IsCurrentBlueprintOwner(const UObject* Owner)
{
	const auto* Runtime = Mod::Env::IBlueprintRuntime::Find();
	return Runtime && Runtime->IsCurrentOwner(Owner);
}

// Binding and delivery establish the current behavior owner before
// checking whether its delegate targets the same implementation.
bool OwnsBehaviorDelegate(const FModExtensionWorld& World, const UObject& Owner, const UModBehavior& Behavior,
                          const FModBehaviorEvent& Delegate)
{
	const auto* Target = Delegate.GetUObject();
	const auto* Function = Target ? Target->FindFunction(Delegate.GetFunctionName()) : nullptr;
	if (!Function || Function->NumParms != 0 || Function->ParmsSize != 0)
	{
		return false;
	}
	for (const UObject* Outer = Target; Outer; Outer = Outer->GetOuter())
	{
		if (Outer == &Behavior || Outer == &Owner)
		{
			return true;
		}
		if (World.Instances.Contains(FObjectKey(Outer)))
		{
			// A sibling implementation cannot borrow this receiver's active frame.
			return false;
		}
	}
	return false;
}

const Mod::API::FCaller* FindOrCreateCaller(FModExtensionWorld& World, UObject& Owner)
{
	const FObjectKey Key(&Owner);
	if (const auto* Caller = World.Callers.Find(Key))
	{
		return Caller;
	}
	const FString& ModId = World.Mods[World.Instances.FindChecked(Key)].Package->ModId;
	const auto Caller = World.FindOrCreateAPICaller(Key, ModId);
	return Caller.IsSuccess() ? Caller.GetValue() : nullptr;
}
} // namespace

EError UModExtensionSubsystem::RegisterBlueprintBehavior(UObject& Owner, FName Id, const TCHAR* Signature,
                                                         FName Function, EStage Stage, FName SourceType)
{
	if (!IsInGameThread())
	{
		return EError::WrongThread;
	}
	if (!State || State->Phase != FModExtensionWorld::EPhase::Preparing || !State->Owns(Owner))
	{
		return EError::NotReady;
	}
	// Automatic callbacks are installed from the host-approved class descriptor.
	// A generated registration may acknowledge that exact binding, never add a
	// second route to ProcessEvent or choose a function on another receiver.
	const auto* Receiver = State->FindReceiver(Owner);
	if (!Receiver || Receiver->Info.Class.Kind != Mod::Env::EExecutorKind::Blueprint ||
	    !IsCurrentBlueprintOwner(&Owner) || !Signature || Function.IsNone() ||
	    !Owner.GetClass()->IsFunctionImplementedInScript(Function) ||
	    (!SourceType.IsNone() && SourceType != FName(*Receiver->Info.Class.ParentTypeId)))
	{
		return EError::PermissionDenied;
	}
	for (const auto& Callback : Receiver->Automatic)
	{
		const auto Published = ChannelStage(Callback.Stage);
		if (Published && *Published == Stage && Callback.OperationId == Id.ToString() &&
		    Callback.SignatureId == Signature)
		{
			return EError::None;
		}
	}
	return EError::NotRegistered;
}

bool UModExtensionSubsystem::GetBlueprintBehaviorSource(UObject& Owner, FName TypeId, const TCHAR* Signature,
                                                        FModPayloadObject& OutSource)
{
	OutSource = {};
	const auto* Incoming = IsInGameThread() && State ? State->EnvironmentFrame : nullptr;
	if (!Incoming || Incoming->Receiver.Owner.Get() != &Owner || !IsCurrentBlueprintOwner(&Owner) || !Signature ||
	    State->Phase != FModExtensionWorld::EPhase::Ready || !State->Owns(Owner) || !Incoming->Source.IsValid() ||
	    Incoming->Source->GetWorld() != GetWorld() ||
	    !FNativeAccess::Resolve(Incoming->Context, Incoming->Target, TypeId, Signature).IsSuccess())
	{
		return false;
	}
	OutSource.ViewId = TypeId;
	OutSource.Context = Incoming->Context;
	OutSource.Object = Incoming->Target;
	return true;
}

bool UModExtensionSubsystem::FindBlueprintBehaviorObject(UObject& Owner, FName Alias, FName TypeId,
                                                         bool bPlayerProvider, uint64& Context, uint64& Object)
{
	if (!IsInGameThread())
	{
		return false;
	}
	const auto World = State;
	const UWorld* Current = GetWorld();
	if (!World || World->Phase != FModExtensionWorld::EPhase::Ready || !World->Owns(Owner) || !Current ||
	    Current->bIsTearingDown || !World->APIRegistry || !World->APIHostOwner.IsValid() ||
	    World->APIHostOwner->GetRegistry() != World->APIRegistry || !IsCurrentBlueprintOwner(&Owner))
	{
		return false;
	}
	auto& Registry = *World->APIRegistry;
	if (bPlayerProvider)
	{
		const auto* Rule = World->FindPlayerRule(Owner, Alias, TypeId);
		auto* Player = Rule ? Rule->Player.Get() : nullptr;
		const auto* Signature = Registry.FindLocalPlayerSignature(TypeId);
		if (!Player || Player->GetWorld() != Current || !Signature)
		{
			return false;
		}
		const auto Key = TPair<FObjectKey, FName>(FObjectKey(&Owner), Alias);
		auto& Providers = World->BehaviorPlayerCallers;
		if (auto* Existing = Providers.Find(Key))
		{
			if (FNativeAccess::OwnsContext(Existing->Context.Context, Existing->Caller) &&
			    FNativeAccess::ResolveObject(Existing->Context.Context, Existing->Object, TypeId, **Signature)
			        .IsSuccess())
			{
				Context = Existing->Context.Context;
				Object = Existing->Object;
				return true;
			}
			FNativeAccess::Close(Existing->Context.Context);
			Registry.RevokeCaller(Existing->Caller);
			Providers.Remove(Key);
		}
		if (Providers.Num() >= 64)
		{
			return false;
		}
		const FString Expected = *Signature;
		const FString& ModId = World->Mods[World->Instances.FindChecked(Key.Key)].Package->ModId;
		auto Bound = World->OpenLocalPlayer(Player, TypeId, *Expected, ModId);
		if (!Bound.IsSuccess())
		{
			return false;
		}
		auto& Result = Bound.GetValue();
		const auto Published = FNativeAccess::Publish(Result.Native.Context, MoveTemp(Result.Binding));
		if (!Published.IsSuccess() || World->Phase != FModExtensionWorld::EPhase::Ready)
		{
			FNativeAccess::Close(Result.Native.Context);
			Registry.RevokeCaller(Result.Caller);
			return false;
		}
		Context = Result.Native.Context;
		Object = Published.GetValue();
		Providers.Add(Key, {MoveTemp(Result.Caller), Result.Native, Object});
		return true;
	}
	const auto* Rule = World->FindObjectRule(Owner, Alias, TypeId);
	auto* Target = Rule ? Rule->Object.Get() : nullptr;
	FString Signature;
	if (!Target || !Registry.FindWorldType(TypeId, Signature))
	{
		return false;
	}
	const auto* Caller = FindOrCreateCaller(*World, Owner);
	if (!Caller)
	{
		return false;
	}
	auto Bound = Registry.BindWorldObject(*Caller, *Target, TypeId, *Signature, Rule->bReadOnly);
	if (!Bound.IsSuccess())
	{
		return false;
	}
	auto* Entry = World->NativeCallers.Find(FObjectKey(&Owner));
	if (!Entry)
	{
		const auto Open = FNativeAccess::Open(Registry, *Caller, false);
		if (!Open.IsSuccess())
		{
			return false;
		}
		Entry = &World->NativeCallers.Add(FObjectKey(&Owner), Open.GetValue());
	}
	auto Published = FNativeAccess::Publish(Entry->Context, MoveTemp(Bound.GetValue()));
	if (!Published.IsSuccess())
	{
		return false;
	}
	Context = Entry->Context;
	Object = Published.GetValue();
	return true;
}

EError UModExtensionSubsystem::BindBlueprintBehaviorEvent(UModBehavior& Behavior, FName Id, const TCHAR* Signature,
                                                          FName SourceType, const FModBehaviorEvent& Delegate,
                                                          FModExtensionToken& Token)
{
	Token = {};
	if (!IsInGameThread())
	{
		return EError::WrongThread;
	}
	UObject* Owner = Behavior.GetBehaviorOwner();
	if (!State || !IsValid(Owner) || !State->Owns(*Owner) || Behavior.GetWorld() != GetWorld())
	{
		return EError::NotReady;
	}
	if (!Delegate.IsBound() || Behavior.bBorrowedBinding || State->LastBehaviorEvent == MAX_uint64)
	{
		return EError::InvalidArgument;
	}
	const auto* Receiver = State->FindReceiver(*Owner);
	if (!Receiver || Receiver->Info.Class.Kind != Mod::Env::EExecutorKind::Blueprint ||
	    !IsCurrentBlueprintOwner(Owner) || !OwnsBehaviorDelegate(*State, *Owner, Behavior, Delegate))
	{
		return EError::PermissionDenied;
	}
	const auto* Definition = State->FindDefinition(Id);
	if (!Definition || Definition->Kind != EKind::Event || !Signature ||
	    !Definition->Signature.Equals(Signature, ESearchCase::CaseSensitive))
	{
		return EError::SignatureMismatch;
	}
	FModEventRequest Request;
	auto& Handler = Request.Handler;
	Handler.Target = &Behavior;
	if (!SourceType.IsNone() && SourceType != Definition->SourceTypeId)
	{
		if (!State->RestrictInheritedSource(*Definition, SourceType, Request.SourceSignature, Handler))
		{
			return EError::SignatureMismatch;
		}
		Request.SourceType = SourceType;
	}
	if (Behavior.BoundContext)
	{
		if (!FNativeAccess::ResolveAnyObject(Behavior.BoundContext, Behavior.BoundObject).IsSuccess())
		{
			return EError::BindingExpired;
		}
		Request.BoundContext = Behavior.BoundContext;
		Request.BoundObject = Behavior.BoundObject;
		Handler.MatchesSource = [Inherits = MoveTemp(Handler.MatchesSource), Context = Behavior.BoundContext,
		                         Object = Behavior.BoundObject](const UObject& Source)
		{ return (!Inherits || Inherits(Source)) && FNativeAccess::MatchesObject(Context, Object, Source); };
	}
	Handler.Key = FName(
	    *FString::Printf(TEXT("behavior-event/%020llu"), static_cast<unsigned long long>(++State->LastBehaviorEvent)));
	Request.Deliver = [WeakState = TWeakPtr<FModExtensionWorld>(State), Target = TWeakObjectPtr(&Behavior), Delegate]()
	{
		const auto World = WeakState.Pin();
		const auto* Frame = World ? World->EnvironmentFrame : nullptr;
		auto* Instance = Target.Get();
		auto* CurrentOwner = Frame ? Frame->Receiver.Owner.Get() : nullptr;
		// A deferred event can outlive the binding that authorized it.
		if (!CurrentOwner || !Instance || !Delegate.IsBound() || !World->Owns(*CurrentOwner) ||
		    Instance->GetBehaviorOwner() != CurrentOwner ||
		    !OwnsBehaviorDelegate(*World, *CurrentOwner, *Instance, Delegate))
		{
			return false;
		}
		Delegate.Execute();
		return true;
	};
	auto& Mod = State->Mods[State->Instances.FindChecked(FObjectKey(Owner))];
	const Mod::Env::FCallbackDesc Binding{Definition->Id.ToString(), Definition->Signature, TEXT("Event")};
	FString Error;
	if (!State->RegisterCallback(Mod, *Receiver, Binding, Error, &Request))
	{
		return Request.Status;
	}
	Token.Id = Request.Token.Id;
	Token.Generation = Request.Token.Generation;
	Token.Serial = Request.Token.Serial;
	return EError::None;
}

void UModExtensionSubsystem::UnbindBlueprintBehaviorEvent(UModBehavior& Behavior, const FModExtensionToken& Token)
{
	UObject* Owner = IsInGameThread() ? Behavior.GetBehaviorOwner() : nullptr;
	if (!IsValid(Owner) || !State || !State->Owns(*Owner) || !IsCurrentBlueprintOwner(Owner))
	{
		return;
	}
	const auto* Receiver = State->FindReceiver(*Owner);
	const FSubscription Registration{Token.Id, Token.Generation, Token.Serial};
	if (Receiver && Receiver->Access && Receiver->Access->UnbindEvent(Registration, Behavior))
	{
		UnregisterOwned(*Owner, Registration, &Behavior);
	}
}

EError UModExtensionSubsystem::ContinueBlueprintBehavior(UObject& Owner)
{
	auto* Frame = IsInGameThread() && State ? State->EnvironmentFrame : nullptr;
	const auto* Runtime = Frame ? Mod::Env::IBlueprintRuntime::Find() : nullptr;
	if (!Runtime || Frame->Receiver.Owner.Get() != &Owner || !Runtime->IsCurrentOwner(&Owner))
	{
		return EError::BindingExpired;
	}
	FString Error;
	return Runtime->Next(Owner, Error) ? EError::None : EError::CallbackFailed;
}
