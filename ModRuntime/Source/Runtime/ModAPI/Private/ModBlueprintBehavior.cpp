// Copyright (c) 2026 Nelaric Contributors
#include "ModExtensionSubsystem.h"

#include "ModAPIHostSubsystem.h"
#include "ModAPINative.h"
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
	const auto Install = [&]<class T>()
	{
		THandlerCalls<T, UObject&> Calls;
		if (Stage == EStage::Event)
		{
			Calls.Event = [Invoke](UObject& Source, T) { return Invoke(Source, {}); };
		}
		else if (Stage == EStage::On)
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
		return RegisterOwned(Owner, Id, {}, MoveTemp(Handler)).GetError();
	};
	switch (Definition->Scalar)
	{
	case EScalar::Float:
		return Install.template operator()<float>();
	case EScalar::Double:
		return Install.template operator()<double>();
	case EScalar::Int32:
		return Install.template operator()<int32>();
	case EScalar::Int64:
		return Install.template operator()<int64>();
	case EScalar::Bool:
		return Install.template operator()<bool>();
	case EScalar::Byte:
		return Install.template operator()<uint8>();
	case EScalar::Projected:
		return Install.template operator()<FPayload>();
	}
	return Fail(EError::SignatureMismatch);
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
	const FObjectKey OwnerKey(&Owner);
	auto* Caller = State->Callers.Find(OwnerKey);
	if (!Caller)
	{
		const FString& ModId = State->Mods[State->Instances.FindChecked(OwnerKey)].Package->ModId;
		auto Created = Registry->CreateCaller(State->APIScope, State->Policy.Grants.FindRef(ModId));
		if (!Created.IsSuccess())
		{
			return false;
		}
		Caller = &State->Callers.Add(OwnerKey, MoveTemp(Created.GetValue()));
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
