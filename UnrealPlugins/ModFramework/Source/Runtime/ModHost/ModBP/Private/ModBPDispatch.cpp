// Copyright (c) 2026 Nelaric Contributors
// Execute only SDK-approved overrides. All authority is borrowed from Dispatch.
#include "ModBPInternal.h"

#include "Engine/World.h"
#include "Engine/LatentActionManager.h"
#include "TimerManager.h"
#include "ModBehavior.h"
#include "ModReflectedService.h"
#include "UObject/StructOnScope.h"

namespace Mod::BP
{
namespace
{
bool DispatchService(UObject& Owner, const Env::FCall& Call, Env::FReply& Reply, FString& Error)
{
	const auto& Message = *Call.Service;
	if (Message.Operation == Env::EServiceOperation::Result || Message.Operation == Env::EServiceOperation::Failure)
	{
		return Env::DeliverServiceResult(Owner, Call);
	}
	Error = TEXT("Invalid Blueprint provider binding: ") + Message.Method;
	const auto* Method = Message.Interface ? Message.Interface->FindMethod(Message.Method) : nullptr;
	UFunction* Function = Method ? Owner.GetClass()->FindFunctionByName(FName(*Method->Name),
	                                                                  EIncludeSuperFlag::ExcludeSuper) : nullptr;
	if (Message.Operation != Env::EServiceOperation::Invoke || !Function || Method->Signature != Call.SignatureId ||
	    Method->bAsync != (Message.Ticket != 0) || Owner.GetClass()->HasAnyClassFlags(CLASS_NewerVersionExists))
	{
		return false;
	}
	FStructOnScope Storage(Function);
	auto* Memory = Storage.GetStructMemory();
	TArray<uint8> Bytes;
	Bytes.Append(Call.Input.GetData(), Call.Input.Num());
	FProperty* Result = nullptr;
	int32 Offset = 0, Index = 0;
	for (TFieldIterator<FProperty> It(Function); It && It->HasAnyPropertyFlags(CPF_Parm); ++It)
	{
		if (Env::Reflection::IsResult(**It))
		{
			Result = *It;
			continue;
		}
		if (!Method->Inputs.IsValidIndex(Index) ||
		    !Env::ServiceValue(**It, It->ContainerPtrToValuePtr<void>(Memory), Method->Inputs[Index++].Type,
		                       *Message.Interface, Bytes, Offset, true))
		{
			return false;
		}
	}
	if (Offset != Bytes.Num() || Index != Method->Inputs.Num())
	{
		return false;
	}
	Owner.ProcessEvent(Function, Memory);
	Offset = 0;
	if (!Method->bAsync && Result &&
	    !Env::ServiceValue(*Result, Result->ContainerPtrToValuePtr<void>(Memory), Method->Result,
	                       *Message.Interface, Reply.Output, Offset, false))
	{
		return false;
	}
	Error.Reset();
	return true;
}

/** @brief One concrete class per host-assigned scope. The environment drains
 * all dispatch frames before Close releases the GC pin and callback
 * references.
 */
class FBlueprintInstance final : public Env::IModInstance
{
public:
	FBlueprintInstance(UObject& Object, const FPreparedClass& Prepared, const FModLoadNotification& Notice)
	    : Receiver(&Object), Overrides(Prepared.Overrides), Notification(Notice)
	{
	}

	UObject* GetReceiver() const override
	{
		return Receiver.Get();
	}

	~FBlueprintInstance() override
	{
		Close();
	}

	bool Dispatch(const Env::FCall& Call, Env::IModCallContext& Context, Env::FReply& Reply, FString& OutError) override
	{
		Reply = {};
		OutError.Reset();
		if (!IsInGameThread() || !IsValid(Receiver.Get()) || bUnloaded)
		{
			OutError = TEXT("Blueprint dispatch requires a live game-thread receiver.");
			return false;
		}
		UObject* Owner = Receiver.Get();
		if (Call.Service)
		{
			return DispatchService(*Owner, Call, Reply, OutError);
		}
		const FOverride* Binding = Overrides.FindByPredicate(
		    [&](const FOverride& Item)
		    { return Matches(Item.Callback, Call.OperationId, Call.SignatureId, Call.Stage); });
		UFunction* Function = Binding ? Binding->Function.Get() : nullptr;
		if (!Function || Function->GetOuter() != Owner->GetClass() ||
		    Owner->GetClass()->HasAnyClassFlags(CLASS_NewerVersionExists) ||
		    Owner->FindFunction(Function->GetFName()) != Function)
		{
			OutError = TEXT("Unbound or expired Blueprint override: ") + Call.OperationId;
			return false;
		}

		if (auto* Instance = Cast<UModInstance>(Owner))
		{
			if (!Call.Input.IsEmpty() || Call.Stage != TEXT("Lifecycle"))
			{
				OutError = TEXT("Invalid Blueprint lifecycle payload.");
				return false;
			}
			if (Call.OperationId == TEXT("OnModLoadCompleted"))
			{
				const FScopedModWorld WorldScope(Instance, nullptr);
				Instance->ExecuteOnModLoadCompleted(Notification);
			}
			else
			{
				Instance->ProcessEvent(Function, nullptr);
			}
		}
		else
		{
			UWorld* World = Owner->GetWorld();
			if (!IsValid(World) || World->bIsTearingDown || World != Owner->GetOuter())
			{
				OutError = TEXT("Blueprint receiver has no live World.");
				return false;
			}
			if (Call.Stage == TEXT("Event"))
			{
				Owner->ProcessEvent(Function, nullptr);
				return true;
			}
			auto* Behavior = Cast<UModBehavior>(Owner);
			EModHookAction Action = EModHookAction::Continue;
			if (!Behavior || !Behavior->DispatchHook(Function->GetFName(), Call.Input, Action, Reply.Output))
			{
				OutError = TEXT("Blueprint Hook value does not match the SDK projection.");
				return false;
			}
			switch (Action)
			{
			case EModHookAction::Continue:
				break;
			case EModHookAction::Replace:
				Reply.Action = Env::ECallbackAction::Replace;
				break;
			case EModHookAction::Cancel:
				Reply.Action = Env::ECallbackAction::Cancel;
				break;
			default:
				OutError = TEXT("Invalid Blueprint Hook action.");
				return false;
			}
		}
		return true;
	}

	bool DispatchSubscription(const Env::FCall& Call, Env::IModCallContext& Context,
	                          const Env::FEventSubscription& Subscription, Env::FReply& Reply,
	                          FString& OutError) override
	{
		Reply = {};
		UObject* Owner = Receiver.Get();
		if (bUnloaded || !IsValid(Owner) || Owner->GetClass()->HasAnyClassFlags(CLASS_NewerVersionExists))
		{
			OutError = TEXT("Expired Blueprint subscription receiver.");
			return false;
		}
		if (!Subscription.Deliver || !Subscription.Deliver())
		{
			OutError = TEXT("Missing or expired reflected delegate.");
			return false;
		}
		return true;
	}

	void Close() override
	{
		check(IsInGameThread());
		if (!Receiver.Get())
		{
			return;
		}
		bUnloaded = true;
		Env::ReleaseServiceResults(*Receiver.Get());
		Overrides.Reset();
		if (UWorld* World = Cast<UWorld>(Receiver->GetOuter()); IsValid(World))
		{
			// A partially activated World may never reach the game's normal
			// ReleaseBehavior path. Do not leave latent work on a dead receiver.
			World->GetLatentActionManager().RemoveActionsForObject(Receiver.Get());
			World->GetTimerManager().ClearAllTimersForObject(Receiver.Get());
		}
		Receiver.Reset();
	}

private:
	TStrongObjectPtr<UObject> Receiver;
	TArray<FOverride> Overrides;
	FModLoadNotification Notification;
	bool bUnloaded = false;
};
} // namespace

TUniquePtr<Env::IModInstance> MakeInstance(UObject& Object, const FPreparedClass& Prepared,
                                           const FModLoadNotification& Notification)
{
	return MakeUnique<FBlueprintInstance>(Object, Prepared, Notification);
}

} // namespace Mod::BP
