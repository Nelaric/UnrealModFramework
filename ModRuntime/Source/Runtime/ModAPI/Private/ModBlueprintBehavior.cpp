// Copyright (c) 2026 Nelaric Contributors
#include "ModExtensionSubsystem.h"

#include "Engine/LocalPlayer.h"
#include "Engine/World.h"
#include "ModAPIHostSubsystem.h"
#include "ModAPINative.h"
#include "ModBehavior.h"
#include "ModExtensionLibrary.h"
#include "ModExtensionWorld.h"
#include "Templates/UnrealTemplate.h"
#include "UObject/Class.h"

namespace Mod::Extension
{
struct FBlueprintBehaviorFrame
{
	FBlueprintBehaviorFrame(UObject& InOwner, UObject& InSource, TFunction<API::EError()> InNext)
	    : Owner(&InOwner), Source(&InSource), Next(MoveTemp(InNext))
	{
	}

	~FBlueprintBehaviorFrame()
	{
		if (Context)
		{
			API::FNativeAccess::Close(Context);
		}
	}

	TWeakObjectPtr<UObject> Owner;
	TWeakObjectPtr<UObject> Source;
	TFunction<API::EError()> Next;
	TSharedRef<const uint8> Lifetime = MakeShared<uint8>(0);
	uint64 Context = 0;
};
} // namespace Mod::Extension

using namespace Mod::Extension;
using Mod::API::EError;
using Mod::API::FNativeAccess;

namespace
{
UFunction* FindBehaviorOverride(const UObject& Owner, FName Function)
{
	UFunction* Found = Owner.FindFunction(Function);
	return Found && Found->NumParms == 0 && Found->ParmsSize == 0 &&
	               Owner.GetClass()->IsFunctionImplementedInScript(Function)
	           ? Found
	           : nullptr;
}

template <class FInvoke> void SetBehaviorCalls(FHandler& Handler, EScalar Scalar, FInvoke Invoke)
{
	const auto Install = [&]<class T>()
	{
		THandlerCalls<T, UObject&> Calls;
		if (Handler.Stage == EStage::Event)
		{
			Calls.Event = [Invoke](UObject& Source, T) { return Invoke(Source, {}); };
		}
		else if (Handler.Stage == EStage::On)
		{
			Calls.Wrap = [Invoke](UObject& Source, T Value, const TNext<T>& Next)
			{
				TCoreResult<T> Result;
				const EError Dispatch = Invoke(Source,
				                               [&]
				                               {
					                               Result = Next(Value);
					                               return Result.Error;
				                               });
				if (Dispatch != EError::None)
				{
					Result.Error = Dispatch;
				}
				return Result;
			};
		}
		else
		{
			Calls.Hook = [Invoke](UObject& Source, T)
			{
				THookDecision<T> Decision;
				Decision.Error = Invoke(Source, {});
				return Decision;
			};
		}
		Handler.SetSourceCalls(MoveTemp(Calls));
	};
	switch (Scalar)
	{
	case EScalar::Float:
		Install.template operator()<float>();
		break;
	case EScalar::Double:
		Install.template operator()<double>();
		break;
	case EScalar::Int32:
		Install.template operator()<int32>();
		break;
	case EScalar::Int64:
		Install.template operator()<int64>();
		break;
	case EScalar::Bool:
		Install.template operator()<bool>();
		break;
	case EScalar::Byte:
		Install.template operator()<uint8>();
		break;
	case EScalar::Projected:
		Install.template operator()<FPayload>();
		break;
	}
}

bool OwnsBehaviorDelegate(const FModExtensionWorld& World, const UObject& Owner, const UModBehavior& Behavior,
                          const FModBehaviorEvent& Delegate)
{
	const auto* Target = Delegate.GetUObject();
	const auto* Function = Target ? Target->FindFunction(Delegate.GetFunctionName()) : nullptr;
	const auto* OwningMod = World.Instances.Find(FObjectKey(&Owner));
	if (!OwningMod || !Function || Function->NumParms != 0 || Function->ParmsSize != 0)
	{
		return false;
	}
	for (const UObject* Outer = Target; Outer; Outer = Outer->GetOuter())
	{
		if (Outer == &Behavior)
		{
			return true;
		}
		if (const auto* Mod = World.Instances.Find(FObjectKey(Outer)))
		{
			return *Mod == *OwningMod;
		}
	}
	return false;
}

Mod::API::FCaller* FindOrCreateCaller(FModExtensionWorld& World, UObject& Owner)
{
	const FObjectKey Key(&Owner);
	if (auto* Caller = World.Callers.Find(Key))
	{
		return Caller;
	}
	const FString& ModId = World.Mods[World.Instances.FindChecked(Key)].Package->ModId;
	auto Result = World.APIRegistry->CreateCaller(World.APIScope, World.Policy.Grants.FindRef(ModId));
	return Result.IsSuccess() ? &World.Callers.Add(Key, MoveTemp(Result.GetValue())) : nullptr;
}
} // namespace

EError UModExtensionSubsystem::RegisterBlueprintBehavior(UObject& Owner, FName Id, const TCHAR* Signature,
                                                         FName Function, EStage Stage, FName SourceType)
{
	if (!IsInGameThread())
	{
		return EError::WrongThread;
	}
	if (!State || State->Phase != FModExtensionWorld::EState::Preparing || !State->Owns(Owner))
	{
		return EError::NotReady;
	}
	const FString& ModId = State->Mods[State->Instances.FindChecked(FObjectKey(&Owner))].Package->ModId;
	const auto Fail = [&](EError Error)
	{
		if (State->RegistrationError.IsEmpty())
		{
			State->RegistrationError =
			    FString::Printf(TEXT("%s: invalid Blueprint behavior override %s for %s (%d)."), *ModId,
			                    *Function.ToString(), *Id.ToString(), static_cast<int32>(Error));
		}
		return Error;
	};
	const FDefinition* Definition = State->FindDefinition(Id);
	if (!Definition)
	{
		return Fail(EError::NotRegistered);
	}
	if (!Signature || Definition->Signature != Signature || !FindBehaviorOverride(Owner, Function))
	{
		return Fail(EError::SignatureMismatch);
	}

	const FString Key = Owner.GetClass()->GetPathName() + TEXT(":") + Function.ToString();
	if (Key.Len() >= NAME_SIZE)
	{
		return Fail(EError::InvalidArgument);
	}
	FHandler Handler;
	Handler.Key = FName(*Key);
	Handler.Target = &Owner;
	Handler.Stage = Stage;
	Handler.Operations = Stage == EStage::On ? EOperation::Wrap : EOperation::None;
	FString SourceSignature;
	if (!SourceType.IsNone() && SourceType != Definition->SourceTypeId &&
	    !State->RestrictInheritedSource(*Definition, SourceType, SourceSignature, Handler))
	{
		return Fail(EError::SignatureMismatch);
	}

	const auto Invoke = [WeakState = TWeakPtr<FModExtensionWorld>(State), Receiver = TWeakObjectPtr<UObject>(&Owner),
	                     Function](UObject& Source, TFunction<EError()> Next)
	{
		const auto World = WeakState.Pin();
		UObject* Instance = Receiver.Get();
		if (!World || !Instance || !IsValid(&Source))
		{
			return EError::BindingExpired;
		}
		UFunction* Override = FindBehaviorOverride(*Instance, Function);
		if (!Override)
		{
			return EError::SignatureMismatch;
		}
		FBlueprintBehaviorFrame Frame(*Instance, Source, MoveTemp(Next));
		const TGuardValue Guard(World->BlueprintBehavior, &Frame);
		Instance->ProcessEvent(Override, nullptr);
		return EError::None;
	};
	SetBehaviorCalls(Handler, Definition->Scalar, Invoke);
	return RegisterOwned(Owner, Id, Signature, MoveTemp(Handler)).GetError();
}

bool UModExtensionSubsystem::GetBlueprintBehaviorSource(UObject& Owner, FName TypeId, const TCHAR* Signature,
                                                        FModPayloadObject& OutSource)
{
	auto* Frame = IsInGameThread() && State ? State->BlueprintBehavior : nullptr;
	if (!Frame || Frame->Owner.Get() != &Owner || !Signature || !State->Owns(Owner))
	{
		return false;
	}
	UObject* Source = Frame->Source.Get();
	const auto* Host = State->APIHostOwner.Get();
	auto* Registry = State->APIRegistry;
	if (!Source || !Registry || !Host || Host->GetRegistry() != Registry)
	{
		return false;
	}
	const auto* Caller = FindOrCreateCaller(*State, Owner);
	if (!Caller)
	{
		return false;
	}
	auto Bound = Registry->BindWorldObject(*Caller, *Source, TypeId, Signature, false);
	if (!Bound.IsSuccess())
	{
		return false;
	}
	auto Borrowed = Bound.GetValue().Borrow(Frame->Lifetime);
	if (!Borrowed.IsSuccess())
	{
		return false;
	}
	if (!Frame->Context)
	{
		const auto Open = FNativeAccess::Open(*Registry, *Caller, false);
		if (!Open.IsSuccess())
		{
			return false;
		}
		Frame->Context = Open.GetValue().Context;
	}
	auto Published = FNativeAccess::Publish(Frame->Context, MoveTemp(Borrowed.GetValue()));
	if (!Published.IsSuccess())
	{
		return false;
	}
	OutSource.ViewId = TypeId;
	OutSource.Context = Frame->Context;
	OutSource.Object = Published.GetValue();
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
	if (!World || World->Phase != FModExtensionWorld::EState::Ready || !World->Owns(Owner) || !Current ||
	    Current->bIsTearingDown || !World->APIRegistry || !World->APIHostOwner.IsValid() ||
	    World->APIHostOwner->GetRegistry() != World->APIRegistry)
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
			if (FNativeAccess::OwnsContext(Existing->Context.Context, Existing->Caller))
			{
				Context = Existing->Context.Context;
				Object = Existing->Context.Scope;
				return true;
			}
			Providers.Remove(Key);
		}
		if (Providers.Num() >= 64)
		{
			return false;
		}
		const FString Expected = *Signature;
		const FString& ModId = World->Mods[World->Instances.FindChecked(Key.Key)].Package->ModId;
		auto Bound =
		    World->APIHostOwner->OpenLocalPlayer(Player, TypeId, *Expected, World->Policy.Grants.FindRef(ModId));
		if (!Bound.IsSuccess())
		{
			return false;
		}
		auto& Result = Bound.GetValue();
		Context = Result.Native.Context;
		Object = Result.Native.Scope;
		Providers.Add(Key, {MoveTemp(Result.Caller), Result.Native});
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
	if (!OwnsBehaviorDelegate(*State, *Owner, Behavior, Delegate))
	{
		return EError::PermissionDenied;
	}
	const auto* Definition = State->FindDefinition(Id);
	if (!Definition || Definition->Kind != EKind::Event || !Signature || Definition->Signature != Signature)
	{
		return EError::SignatureMismatch;
	}
	FHandler Handler;
	Handler.Stage = EStage::Event;
	Handler.Target = &Behavior;
	FString SourceSignature;
	if (!SourceType.IsNone() && SourceType != Definition->SourceTypeId &&
	    !State->RestrictInheritedSource(*Definition, SourceType, SourceSignature, Handler))
	{
		return EError::SignatureMismatch;
	}
	if (Behavior.BoundContext)
	{
		if (!FNativeAccess::ResolveAnyObject(Behavior.BoundContext, Behavior.BoundObject).IsSuccess())
		{
			return EError::BindingExpired;
		}
		Handler.MatchesSource = [Inherits = MoveTemp(Handler.MatchesSource), Context = Behavior.BoundContext,
		                         Object = Behavior.BoundObject](const UObject& Source)
		{ return (!Inherits || Inherits(Source)) && FNativeAccess::MatchesObject(Context, Object, Source); };
	}
	Handler.Key = FName(
	    *FString::Printf(TEXT("behavior-event/%020llu"), static_cast<unsigned long long>(++State->LastBehaviorEvent)));
	SetBehaviorCalls(Handler, Definition->Scalar,
	                 [WeakState = TWeakPtr<FModExtensionWorld>(State), Receiver = TWeakObjectPtr(&Behavior),
	                  Delegate](UObject& Source, TFunction<EError()>)
	                 {
		                 const auto World = WeakState.Pin();
		                 auto* Instance = Receiver.Get();
		                 const UObject* Mod = Instance ? Instance->GetBehaviorOwner() : nullptr;
		                 if (World && Mod && OwnsBehaviorDelegate(*World, *Mod, *Instance, Delegate))
		                 {
			                 FBlueprintBehaviorFrame Frame(*Instance, Source, {});
			                 const TGuardValue Guard(World->BlueprintBehavior, &Frame);
			                 Delegate.ExecuteIfBound();
		                 }
		                 return EError::None;
	                 });
	const auto Result = RegisterOwned(*Owner, Id, Signature, MoveTemp(Handler));
	if (Result.IsSuccess())
	{
		const auto& Value = Result.GetValue();
		Token.Id = Value.Id;
		Token.Generation = Value.Generation;
		Token.Serial = Value.Serial;
	}
	return Result.GetError();
}

void UModExtensionSubsystem::UnbindBlueprintBehaviorEvent(UModBehavior& Behavior, const FModExtensionToken& Token)
{
	if (UObject* Owner = Behavior.GetBehaviorOwner())
	{
		UnregisterOwned(*Owner, {Token.Id, Token.Generation, Token.Serial}, &Behavior);
	}
}

EError UModExtensionSubsystem::ContinueBlueprintBehavior(UObject& Owner)
{
	auto* Frame = IsInGameThread() && State ? State->BlueprintBehavior : nullptr;
	if (!Frame || Frame->Owner.Get() != &Owner || !Frame->Next)
	{
		return EError::BindingExpired;
	}
	const TGuardValue Guard(State->BlueprintBehavior, static_cast<FBlueprintBehaviorFrame*>(nullptr));
	return Frame->Next();
}
