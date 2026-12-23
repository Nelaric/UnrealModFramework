// Copyright (c) 2026 Nelaric Contributors
// Resolve SDK handles inside one receiver and World. Guests cannot supply host contexts or class paths.
#include "ModEnvironmentObjects.h"
#include "ModEnvironmentAssets.h"
#include "ModSdkBindings.h"

#include "Components/ActorComponent.h"
#include "Engine/LocalPlayer.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "ModAPIHostSubsystem.h"
#include "ModExtensionWorld.h"

namespace Mod::Extension
{
using API::EError;
using API::FNativeAccess;
using API::FProjectedCall;

FModObjectAccess::FModObjectAccess(FModExtensionWorld& InWorld, UObject& InOwner)
    : World(InWorld.AsShared()), Owner(&InOwner)
{
}

void FModObjectAccess::Close()
{
	if (PersistentContext.Context)
	{
		FNativeAccess::Close(PersistentContext.Context);
		PersistentContext = {};
	}
	ObjectLeases.Reset();
	RetainableObjects.Reset();
	Subscriptions.Reset();
	const auto State = World.Pin();
	for (const auto& Entry : PlayerProviders)
	{
		FNativeAccess::Close(Entry.Value.Context.Context);
		if (State && State->HasCurrentAPIRegistry() && State->APIRegistry)
		{
			State->APIRegistry->RevokeCaller(Entry.Value.Caller);
		}
	}
	PlayerProviders.Reset();
	Owner.Reset();
	World.Reset();
}

FModObjectAccess::FEventKey FModObjectAccess::EventKey(const FSubscription& Token, uint32 DelegateId)
{
	return DelegateId ? FEventKey(NAME_None, DelegateId) : FEventKey(Token.Id, Token.Serial);
}

const FModObjectAccess::FRegisteredEvent* FModObjectAccess::FindEvent(const FSubscription& Token,
                                                                      uint32 DelegateId) const
{
	const auto* Event = Subscriptions.Find(EventKey(Token, DelegateId));
	return Event && Event->Token.Id == Token.Id && Event->Token.Generation == Token.Generation &&
	               Event->Token.Serial == Token.Serial
	           ? Event
	           : nullptr;
}

bool FModObjectAccess::OwnsSubscription(const Env::FEventSubscription& Subscription) const
{
	const FSubscription Token{FName(*Subscription.Callback.OperationId, FNAME_Find), Subscription.WorldId,
	                          Subscription.Serial};
	const auto* Event = FindEvent(Token, Subscription.DelegateId);
	return Event && Event->Binding.Get() == &Subscription && Event->Target.IsValid();
}

bool FModObjectAccess::UnbindEvent(const FSubscription& Token, const UObject& Target)
{
	const auto* Event = FindEvent(Token, 0);
	if (!Event || Event->Target.Get() != &Target)
	{
		return false;
	}
	Subscriptions.Remove(EventKey(Token, 0));
	return true;
}

void FModObjectAccess::ForgetEvent(const FSubscription& Token, uint32 DelegateId)
{
	if (FindEvent(Token, DelegateId))
	{
		Subscriptions.Remove(EventKey(Token, DelegateId));
	}
}

uint64 FModObjectAccess::FindContext(const FModCallFrame& Frame, uint64 Token) const
{
	auto* Instance = Owner.Get();
	const auto State = World.Pin();
	if (!Token || !Instance || !State || State.Get() != Frame.State || Frame.Receiver.Owner.Get() != Instance)
	{
		return 0;
	}
	const auto Contains = [Token](uint64 Context)
	{ return Context && FNativeAccess::ResolveAnyObject(Context, Token).IsSuccess(); };
	// Only consult the current frame, never the suspended parent's context.
	if (Contains(Frame.Context))
	{
		return Frame.Context;
	}
	if (Contains(PersistentContext.Context))
	{
		return PersistentContext.Context;
	}
	const FObjectKey Key(Instance);
	if (const auto* Native = State->NativeCallers.Find(Key); Native && Contains(Native->Context))
	{
		return Native->Context;
	}
	for (const auto& Entry : PlayerProviders)
	{
		const auto& Provider = Entry.Value;
		if (Contains(Provider.Context.Context) && FNativeAccess::OwnsContext(Provider.Context.Context, Provider.Caller))
		{
			return Provider.Context.Context;
		}
	}
	for (const auto& Entry : State->BehaviorPlayerCallers)
	{
		const auto& Provider = Entry.Value;
		if (Entry.Key.Key == Key && Contains(Provider.Context.Context) &&
		    FNativeAccess::OwnsContext(Provider.Context.Context, Provider.Caller))
		{
			return Provider.Context.Context;
		}
	}
	return State->FindProviderContext(*Instance, Token);
}

EError FModObjectAccess::ResolveAlias(const FString& Operation, FName Alias, FName Type, uint64& Token)
{
	Token = 0;
	const auto State = World.Pin();
	auto* Instance = Owner.Get();
	auto* Current = State ? State->World.Get() : nullptr;
	if (!Current || Current->bIsTearingDown || !Instance || State->Phase != FModExtensionWorld::EPhase::Ready ||
	    !State->HasCurrentAPIRegistry() || !State->APIRegistry || !State->Owns(*Instance))
	{
		return EError::NotReady;
	}
	const FObjectKey OwnerKey(Instance);
	const FString& ModId = State->Mods[State->Instances.FindChecked(OwnerKey)].Package->ModId;
	if (Operation == TEXT("FindPlayerProvider"))
	{
		const auto* Rule = State->FindPlayerRule(*Instance, Alias, Type);
		auto* Player = Rule ? Rule->Player.Get() : nullptr;
		const auto* Signature = State->APIRegistry->FindLocalPlayerSignature(Type);
		if (!Player || Player->GetWorld() != Current || !Signature)
		{
			return EError::PermissionDenied;
		}
		if (const auto* Provider = PlayerProviders.Find(Alias))
		{
			if (FNativeAccess::OwnsContext(Provider->Context.Context, Provider->Caller) &&
			    FNativeAccess::ResolveObject(Provider->Context.Context, Provider->Object, Type, **Signature)
			        .IsSuccess())
			{
				Token = Provider->Object;
				return EError::None;
			}
			FNativeAccess::Close(Provider->Context.Context);
			State->APIRegistry->RevokeCaller(Provider->Caller);
			PlayerProviders.Remove(Alias);
		}
		if (PlayerProviders.Num() >= 64)
		{
			return EError::Conflict;
		}
		const FString Expected = *Signature;
		auto Bound = State->OpenLocalPlayer(Player, Type, *Expected, ModId);
		if (!Bound.IsSuccess())
		{
			return Bound.GetError();
		}
		auto& Result = Bound.GetValue();
		const auto Published = FNativeAccess::Publish(Result.Native.Context, MoveTemp(Result.Binding));
		if (!Published.IsSuccess() || State->Phase != FModExtensionWorld::EPhase::Ready)
		{
			FNativeAccess::Close(Result.Native.Context);
			State->APIRegistry->RevokeCaller(Result.Caller);
			return EError::BindingExpired;
		}
		Token = Published.GetValue();
		PlayerProviders.Add(Alias, {MoveTemp(Result.Caller), Result.Native, Token});
		return EError::None;
	}

	const auto* Entry = State->FindObjectRule(*Instance, Alias, Type);
	if (!Entry)
	{
		return EError::PermissionDenied;
	}
	const FNativeObjectRule Rule = *Entry;
	FString Signature;
	State->APIRegistry->FindWorldType(Type, Signature);
	if (Signature.IsEmpty())
	{
		return EError::NotRegistered;
	}
	UObject* Object = Rule.Object.Get();
	if (Operation != TEXT("FindObject"))
	{
		if (Rule.Class.IsNull() || (Operation == TEXT("CreateObject") && !Rule.bCreate))
		{
			return EError::PermissionDenied;
		}
		// Only the host rule can designate a class. Loading can reenter teardown.
		UClass* Class = Rule.Class.TryLoadClass<UObject>();
		if (State->Phase != FModExtensionWorld::EPhase::Ready || !State->HasCurrentAPIRegistry())
		{
			return EError::BindingExpired;
		}
		const UClass* View = State->APIRegistry->FindWorldType(Type, Signature);
		if (!IsValid(Class) || !View || !Class->IsChildOf(View) ||
		    !Class->GetPathName().Equals(Rule.Class.ToString(), ESearchCase::CaseSensitive))
		{
			return EError::ObjectUnavailable;
		}
		if (Operation == TEXT("LoadClass"))
		{
			return EError::None;
		}
		if (Class->HasAnyClassFlags(CLASS_Abstract | CLASS_Deprecated | CLASS_NewerVersionExists) ||
		    Class->IsChildOf(AActor::StaticClass()) || Class->IsChildOf(UActorComponent::StaticClass()))
		{
			return EError::PermissionDenied;
		}
		Object = NewObject<UObject>(Current, Class, NAME_None, RF_Transient);
	}
	if (!IsValid(Object) || State->Phase != FModExtensionWorld::EPhase::Ready || !State->HasCurrentAPIRegistry())
	{
		return EError::BindingExpired;
	}
	const auto Caller = State->FindOrCreateAPICaller(OwnerKey, ModId);
	if (!Caller.IsSuccess())
	{
		return Caller.GetError();
	}
	if (!PersistentContext.Context)
	{
		const auto Open = FNativeAccess::Open(*State->APIRegistry, *Caller.GetValue(), false);
		if (!Open.IsSuccess())
		{
			return Open.GetError();
		}
		PersistentContext = Open.GetValue();
	}
	auto View = State->APIRegistry->BindWorldObject(*Caller.GetValue(), *Object, Type, *Signature, Rule.bReadOnly,
	                                                Operation == TEXT("CreateObject"));
	if (!View.IsSuccess())
	{
		return View.GetError();
	}
	auto Published = FNativeAccess::Publish(PersistentContext.Context, MoveTemp(View.GetValue()));
	if (!Published.IsSuccess())
	{
		return Published.GetError();
	}
	Token = Published.GetValue();
	if (Rule.bRetain)
	{
		RetainableObjects.Add(Token);
	}
	return EError::None;
}

EError FModObjectAccess::Reference(const FString& Operation, uint64 Context, uint64 Object)
{
	if (!Context || Context != PersistentContext.Context || !RetainableObjects.Contains(Object))
	{
		return EError::PermissionDenied;
	}
	if (Operation == TEXT("ReleaseReference"))
	{
		auto* Lease = ObjectLeases.Find(Object);
		if (!Lease)
		{
			return EError::BindingExpired;
		}
		if (--Lease->Count == 0)
		{
			ObjectLeases.Remove(Object);
		}
		return EError::None;
	}
	UObject* Target = FNativeAccess::RetainableObject(Context, Object);
	if (!Target)
	{
		return EError::BindingExpired;
	}
	if (auto* Lease = ObjectLeases.Find(Object))
	{
		if (Lease->Count == MAX_uint32)
		{
			return EError::Conflict;
		}
		++Lease->Count;
	}
	else
	{
		if (ObjectLeases.Num() >= 256)
		{
			return EError::Conflict;
		}
		ObjectLeases.Add(Object, {TStrongObjectPtr<UObject>(Target), 1});
	}
	return EError::None;
}

bool FModObjectAccess::Invoke(FModCallFrame& Frame, const Env::FCall& Call, Env::FReply& Reply, FString& Error)
{
	Reply = {};
	auto* State = Frame.State;
	const auto& Operation = Call.OperationId;
	auto Bytes = Call.Input;
	const auto ContextFor = [&](uint64 Token) { return FindContext(Frame, Token); };
	auto Fail = [&](EError Status)
	{
		Error = FString::Printf(TEXT("Rejected game operation %s (%d)."), *Operation, static_cast<int32>(Status));
		return false;
	};
	if (!State || !State->World.IsValid() || State->World->bIsTearingDown ||
	    (State->Phase != FModExtensionWorld::EPhase::Ready && !State->bBindingServices &&
	     (!State->CleanupOwner || *State->CleanupOwner != FObjectKey(Owner.Get()))))
	{
		return Fail(EError::NotReady);
	}
	if (Call.Stage == TEXT("API"))
	{
		uint64 Token = 0;
		if (!FProjectedCall::ReadNumber(Bytes, Token))
		{
			return Fail(EError::InvalidArgument);
		}
		const auto* Catalog = Env::GetGameCatalog();
		const auto* Published = Catalog ? Catalog->Operations.Find(Operation) : nullptr;
		if (!Published || !Published->Method.Id.Equals(Operation, ESearchCase::CaseSensitive) ||
		    !Published->Method.Signature.Equals(Call.SignatureId, ESearchCase::CaseSensitive) ||
		    !Env::ValidateGameValues(Published->Method, false, Bytes))
		{
			return Fail(EError::SignatureMismatch);
		}
		const uint64 Context = Token ? ContextFor(Token) : Frame.Context;
		const uint64 Target = Token ? Token : Frame.Target;
		const auto AssetFor = [&Frame](uint64 Id) -> UObject*
		{ return Frame.Receiver.Assets ? Frame.Receiver.Assets->Find(Id) : nullptr; };
		const auto Status = FNativeAccess::InvokeProjected(Context, Target, Operation, Call.SignatureId, Bytes,
		                                                   ContextFor, Reply.Output, AssetFor);
		if (Status != EError::None)
		{
			return Fail(Status);
		}
		return Env::ValidateGameValues(Published->Method, true, Reply.Output) || Fail(EError::SignatureMismatch);
	}
	if (Call.Stage != TEXT("SDK") || Call.SignatureId != TEXT("umf.sdk.v1"))
	{
		return Fail(EError::SignatureMismatch);
	}
	if (Operation == TEXT("Subscribe") || Operation == TEXT("Unsubscribe"))
	{
		auto* Instance = Cast<UModEnvironmentOwner>(Owner.Get());
		auto* Extensions = State->World->GetSubsystem<UModExtensionSubsystem>();
		if (!Instance || !Extensions || State->Phase != FModExtensionWorld::EPhase::Ready || !Call.Event ||
		    !Bytes.IsEmpty() || !Call.Event->DelegateId)
		{
			return Fail(EError::InvalidArgument);
		}
		const uint32 Token = Call.Event->DelegateId;
		const FEventKey Key(NAME_None, Token);
		if (Operation == TEXT("Unsubscribe"))
		{
			FRegisteredEvent Event;
			if (!Subscriptions.RemoveAndCopyValue(Key, Event))
			{
				return Fail(EError::BindingExpired);
			}
			Extensions->Unregister(*Instance, Event.Token);
			return true;
		}
		const auto& Decoded = *Call.Event;
		if (Subscriptions.Contains(Key) || Decoded.OperationId.IsEmpty() || Decoded.OperationId.Len() >= NAME_SIZE ||
		    Decoded.SignatureId.IsEmpty() || !Decoded.Width)
		{
			return Fail(EError::InvalidArgument);
		}
		Env::FCallbackDesc Binding{Decoded.OperationId, Decoded.SignatureId, TEXT("Delegate")};
		FModEventRequest Request;
		Request.DelegateId = Token;
		Request.Width = Decoded.Width;
		auto& Mod = State->Mods[State->Instances.FindChecked(FObjectKey(Instance))];
		const auto* Event = State->FindDefinition(FName(*Binding.OperationId, FNAME_Find));
		if (!Event || Event->Kind != EKind::Event ||
		    !Event->Signature.Equals(Binding.SignatureId, ESearchCase::CaseSensitive) ||
		    !Event->Id.ToString().Equals(Binding.OperationId, ESearchCase::CaseSensitive) ||
		    !Mod.Package->Extensions.Contracts.ContainsByPredicate(
		        [Event](const auto& Contract)
		        { return Contract.Id == Event->Id && Contract.Signature == Event->Signature; }))
		{
			return Fail(EError::PermissionDenied);
		}
		if (!State->RegisterCallback(Mod, Frame.Receiver, Binding, Error, &Request))
		{
			return false;
		}
		Reply.Subscription = Request.Receipt;
		return true;
	}
	if (Operation == TEXT("FindObject") || Operation == TEXT("LoadClass") || Operation == TEXT("CreateObject") ||
	    Operation == TEXT("FindPlayerProvider"))
	{
		FString Alias, Type;
		if (!FProjectedCall::ReadText(Bytes, Alias) || !FProjectedCall::ReadText(Bytes, Type) || !Bytes.IsEmpty() ||
		    Alias.IsEmpty() || Alias.Len() >= NAME_SIZE || Type.IsEmpty() || Type.Len() >= NAME_SIZE)
		{
			return Fail(EError::InvalidArgument);
		}
		uint64 Token = 0;
		const auto Status = ResolveAlias(Operation, FName(*Alias, FNAME_Find), FName(*Type, FNAME_Find), Token);
		if (Status != EError::None)
		{
			return Fail(Status);
		}
		Reply.Output.Append(reinterpret_cast<const uint8*>(&Token), sizeof(Token));
		return true;
	}
	if (Operation == TEXT("ValidateReference") || Operation == TEXT("RetainReference") ||
	    Operation == TEXT("ReleaseReference"))
	{
		uint64 Token = 0;
		if (!FProjectedCall::ReadNumber(Bytes, Token) || !Bytes.IsEmpty() || !Token)
		{
			return Fail(EError::InvalidArgument);
		}
		const uint64 Context = ContextFor(Token);
		if (Operation == TEXT("ValidateReference"))
		{
			Reply.Output.Add(Context || (Frame.Receiver.Assets && Frame.Receiver.Assets->Find(Token)) ? 1 : 0);
			return true;
		}
		const auto Status = Reference(Operation, Context, Token);
		return Status == EError::None || Fail(Status);
	}
	return Fail(EError::NotRegistered);
}
} // namespace Mod::Extension
