// Copyright (c) 2026 Nelaric Contributors
// Owns approved program descriptions, backend leases and independently retired scopes.
#include "ModEnv.h"

#include "ModExecutorLease.h"
#include "ModSdkCallFrame.h"
#include "Containers/StringView.h"
#include "CoreGlobals.h"
#include "Misc/ScopeExit.h"

namespace Mod::Env
{
namespace Private
{
/** @brief Exact incoming callback identity. Views refer to the frozen class
 * or a live call.
 */
struct FCallbackKey
{
	FStringView OperationId;
	FStringView SignatureId;
	FStringView Stage;

	bool operator==(const FCallbackKey& Other) const
	{
		return OperationId.Equals(Other.OperationId, ESearchCase::CaseSensitive) &&
		       SignatureId.Equals(Other.SignatureId, ESearchCase::CaseSensitive) &&
		       Stage.Equals(Other.Stage, ESearchCase::CaseSensitive);
	}

	friend uint32 GetTypeHash(const FCallbackKey& Key)
	{
		return HashCombineFast(HashCombineFast(GetTypeHash(Key.OperationId), GetTypeHash(Key.SignatureId)),
		                       GetTypeHash(Key.Stage));
	}
};

static bool HasIdentity(const FString& Id)
{
	// A later string-based lookup must see the same identity as the length-aware projection.
	return !Id.IsEmpty() && FCString::Strlen(*Id) == Id.Len();
}

static bool IsValidScope(EScope Scope)
{
	return Scope == EScope::GameInstance || Scope == EScope::World;
}

static bool IsValidOrder(const FString& ModId, const FString& Stage, const FCallbackOrder& Order)
{
	if (Stage.Equals(TEXT("Lifecycle"), ESearchCase::CaseSensitive))
	{
		return Order.Priority == 0 && Order.Before.IsEmpty() && Order.After.IsEmpty();
	}
	// Targets are canonical package IDs. Only the host knows which Mods participate in this stage.
	TSet<FStringView> Seen;
	for (const auto* List : {&Order.Before, &Order.After})
	{
		if (List->Num() > 32)
		{
			return false;
		}
		for (const FString& Id : *List)
		{
			FGuid Guid;
			if (!FGuid::ParseExact(Id, EGuidFormats::Digits, Guid) || !Guid.IsValid() ||
			    !Id.Equals(Guid.ToString(EGuidFormats::DigitsLower), ESearchCase::CaseSensitive) || Id == ModId)
			{
				return false;
			}
			bool bDuplicate = false;
			Seen.Add(FStringView(Id), &bDuplicate);
			if (bDuplicate)
			{
				return false;
			}
		}
	}
	return true;
}

/** @brief The host resolves SDK parents. Here only the implementation and
 * its bindings must be unique.
 */
struct FPreparedClass
{
	const FClassDesc* Description = nullptr;
	TSet<FCallbackKey> Callbacks;
	IModExecutor* Executor = nullptr;

	bool Bind(const FClassDesc& Class, FString& OutError)
	{
		if (!HasIdentity(Class.ClassId) || !HasIdentity(Class.ParentTypeId) || !HasIdentity(Class.Entry) ||
		    !IsValidScope(Class.Scope) || !Class.ExecutorId.IsValid())
		{
			OutError = Class.ClassId + TEXT(": incomplete class identity, entry, scope or executor ID.");
			return false;
		}
		Description = &Class;
		for (const FCallbackDesc& Callback : Class.Callbacks)
		{
			if (!HasIdentity(Callback.OperationId) || !HasIdentity(Callback.SignatureId) ||
			    !HasIdentity(Callback.Stage))
			{
				OutError = Class.ClassId + TEXT(": incomplete callback binding.");
				return false;
			}
			bool bDuplicate = false;
			Callbacks.Add(FCallbackKey{Callback.OperationId, Callback.SignatureId, Callback.Stage}, &bDuplicate);
			if (bDuplicate)
			{
				OutError = Class.ClassId + TEXT(": duplicate callback binding for ") + Callback.OperationId;
				return false;
			}
		}
		return true;
	}
};

/// A scope keeps creation order even while its IDs are being revoked.
struct FActiveScope
{
	EScope Kind;
	uint64 ScopeId;
	TArray<uint64> InstanceIds;
	bool bRetiring = false;
};

/// Scope and class live through the last dispatch and instance destruction.
struct FActiveInstance
{
	FActiveScope* Scope = nullptr;
	const FPreparedClass* Class = nullptr;
	TUniquePtr<IModInstance> Target;
};

// Game Thread only. Failed activations and reopened environments never recycle IDs.
static uint64 AllocateInstanceId()
{
	static uint64 NextId = 1;
	return NextId == 0 ? 0 : NextId++;
}

/** @brief Account for every request that can enqueue work and for delivery
 * of queued work.
 * @details The host owns
 * the actual queue and its outstanding item limit.
 * Each environment has a separate admission window for the current
 * engine
 * frame.
 */
struct FFrameAllowance
{
	static constexpr int32 MaxRequests = 4096;
	static constexpr int64 MaxBytes = 64 * 1024 * 1024;
	uint64 FrameNumber = 0;
	int32 RequestsLeft = MaxRequests;
	int64 BytesLeft = MaxBytes;

	void BeginRequest()
	{
		if (FrameNumber != GFrameCounter)
		{
			FrameNumber = GFrameCounter;
			RequestsLeft = MaxRequests;
			BytesLeft = MaxBytes;
		}
	}
};

/// Shared by the entire synchronous dispatch tree, even across environments.
struct FChainAllowance
{
	static constexpr int32 MaxDepth = 32;
	int32 HostCallsLeft = 1024;
	int32 DispatchesLeft = 1024;
	int64 BytesLeft = 16 * 1024 * 1024;

	bool ChargeBytes(FFrameAllowance& Frame, int64 Bytes, FString& OutError)
	{
		if (Bytes < 0 || Bytes > BytesLeft || Bytes > Frame.BytesLeft)
		{
			OutError = TEXT("Mod call byte budget exhausted.");
			return false;
		}
		BytesLeft -= Bytes;
		Frame.BytesLeft -= Bytes;
		return true;
	}

	bool Admit(FFrameAllowance& Frame, const FCall& Call, bool bHostCall, FString& OutError)
	{
		Frame.BeginRequest();
		int32& Remaining = bHostCall ? HostCallsLeft : DispatchesLeft;
		if (!Remaining || !Frame.RequestsLeft)
		{
			OutError = TEXT("Mod call or queued work budget exhausted.");
			return false;
		}
		--Remaining;
		--Frame.RequestsLeft;
		if (Call.Input.Num() < 0 || (Call.Input.Num() && !Call.Input.GetData()))
		{
			OutError = TEXT("Invalid Mod call input view.");
			return false;
		}
		int64 Characters = int64(Call.OperationId.Len()) + Call.SignatureId.Len() + Call.Stage.Len();
		int64 DataBytes = Call.Input.Num();
		if (Call.Service)
		{
			Characters += Call.Service->Method.Len();
			DataBytes += sizeof(Call.Service->Operation) + sizeof(Call.Service->Ticket) + sizeof(Call.Service->Target);
		}
		if (Call.Event)
		{
			Characters += int64(Call.Event->OperationId.Len()) + Call.Event->SignatureId.Len();
			DataBytes += sizeof(Call.Event->DelegateId) + sizeof(Call.Event->Width);
		}
		return ChargeBytes(Frame, Characters * sizeof(TCHAR) + DataBytes, OutError);
	}
};

/// Only the innermost Game Thread callback may use its borrowed context.
class FCallFrame final : public IModCallContext
{
public:
	FCallFrame(IModHost& InHost, uint64 InId, FActiveInstance& InInstance, FFrameAllowance& InFrame)
	    : Host(InHost), InstanceId(InId), Instance(InInstance), Frame(InFrame), Parent(Current),
	      Chain(Parent ? Parent->Chain : RootAllowance), Depth(Parent ? Parent->Depth + 1 : 1)
	{
	}

	bool Run(const FCall& Call, FReply& Reply, FString& OutError, const FEventSubscription* Subscription,
	         const FActiveScope* World)
	{
		if (Depth > FChainAllowance::MaxDepth)
		{
			OutError = TEXT("Mod dispatch nesting limit exceeded.");
			return false;
		}
		if (!Chain.Admit(Frame, Call, false, OutError))
		{
			return false;
		}
		const FCallbackKey Requested{Call.OperationId, Call.SignatureId, Call.Stage};
		if (Call.Stage == TEXT("Asset"))
		{
			if (Subscription || Call.Event || Call.Service || !Host.IsAssetDelivery(InstanceId, Call))
			{
				OutError = TEXT("Unexpected asset completion.");
				return false;
			}
		}
		else if (Call.Service)
		{
			if (Subscription || Call.Event || !Call.Stage.Equals(TEXT("Service"), ESearchCase::CaseSensitive) ||
			    !Host.IsServiceDelivery(InstanceId, Call))
			{
				OutError = TEXT("Unauthorized service dispatch.");
				return false;
			}
		}
		else if (Subscription)
		{
			if (!World || World->bRetiring || !MatchesSubscription(*Subscription, Requested) ||
			    !Host.IsSubscriptionActive(*Subscription))
			{
				OutError = TEXT("Expired or mismatched Mod event subscription.");
				return false;
			}
			SubscriptionWorld = World;
		}
		else
		{
			Binding = Instance.Class->Callbacks.Find(Requested);
			if (!Binding || Call.Stage.Equals(TEXT("Delegate"), ESearchCase::CaseSensitive))
			{
				OutError = Instance.Class->Description->ClassId + TEXT(": unbound callback, signature or stage.");
				return false;
			}
		}

		Current = this;
		ON_SCOPE_EXIT
		{
			Current = Parent;
		};
		FSdkCallFrame SdkFrame{Instance.Target->GetReceiver(), *this, Call, {}};
		const TGuardValue SdkGuard(ActiveSdkCall, &SdkFrame);
		FReply Candidate;
		const bool bSucceeded =
		    Subscription ? Instance.Target->DispatchSubscription(Call, *this, *Subscription, Candidate, OutError)
		                 : Instance.Target->Dispatch(Call, *this, Candidate, OutError);
		if (!SdkFrame.NextError.IsEmpty())
		{
			OutError = MoveTemp(SdkFrame.NextError);
			return false;
		}
		if (bSucceeded && Call.Stage.Equals(TEXT("On"), ESearchCase::CaseSensitive) && !bConsumed)
		{
			OutError = TEXT("An On override must call Next exactly once.");
			return false;
		}
		return Complete(bSucceeded, Candidate, Reply, OutError);
	}

	bool Invoke(const FCall& Call, FReply& Reply, FString& OutError) override
	{
		return Forward(Call, Reply, OutError, false);
	}

	bool Next(const FCall& Call, FReply& Reply, FString& OutError) override
	{
		return Forward(Call, Reply, OutError, true);
	}

private:
	bool MatchesSubscription(const FEventSubscription& Subscription, const FCallbackKey& Requested) const
	{
		const auto& Event = Subscription.Callback;
		if (Subscription.InstanceId != InstanceId || !Subscription.Serial ||
		    !(Requested == FCallbackKey{Event.OperationId, Event.SignatureId, Event.Stage}))
		{
			return false;
		}
		if (Subscription.Deliver)
		{
			return !Subscription.DelegateId && Event.Stage.Equals(TEXT("Event"), ESearchCase::CaseSensitive);
		}
		return !Subscription.Deliver && Subscription.DelegateId != 0 &&
		       Event.Stage.Equals(TEXT("Delegate"), ESearchCase::CaseSensitive);
	}

	bool IsRetiring() const
	{
		return Instance.Scope->bRetiring || (SubscriptionWorld && SubscriptionWorld->bRetiring);
	}

	bool Forward(const FCall& Call, FReply& Reply, FString& OutError, bool bNext)
	{
		Reply = {};
		OutError.Reset();
		if (!IsInGameThread() || Current != this || bInHost || IsRetiring())
		{
			OutError = TEXT("Mod call context is suspended or revoked.");
			return false;
		}
		if (!Chain.Admit(Frame, Call, true, OutError))
		{
			return false;
		}
		if (!HasIdentity(Call.OperationId) || !HasIdentity(Call.SignatureId) || !HasIdentity(Call.Stage))
		{
			OutError = TEXT("Incomplete Mod host call identity.");
			return false;
		}
		if (bNext)
		{
			const FCallbackKey Requested{Call.OperationId, Call.SignatureId, Call.Stage};
			if (!Binding || bConsumed || !Binding->Stage.Equals(FStringView(TEXT("On")), ESearchCase::CaseSensitive) ||
			    !(*Binding == Requested))
			{
				OutError = TEXT("Next requires the current unconsumed On binding.");
				return false;
			}
			// Downstream execution may reenter or commit before reporting failure.
			bConsumed = true;
		}

		// Outgoing API bindings belong to the host. Incoming callbacks confer no API access.
		bInHost = true;
		const TGuardValue<FSdkCallFrame*> Suspend(ActiveSdkCall, nullptr);
		FReply Candidate;
		const bool bSucceeded = bNext ? Host.Next(InstanceId, Call, Candidate, OutError)
		                              : Host.Invoke(InstanceId, Call, Candidate, OutError);
		bInHost = false;
		return Complete(bSucceeded, Candidate, Reply, OutError);
	}

	bool Complete(bool bSucceeded, FReply& Candidate, FReply& Reply, FString& OutError)
	{
		if (!bSucceeded)
		{
			if (OutError.IsEmpty())
			{
				OutError = TEXT("Mod call failed without a diagnostic.");
			}
			return false;
		}
		// The callee may have retired this World or the entire environment.
		if (IsRetiring())
		{
			OutError = TEXT("Mod scope retired during the call.");
			return false;
		}
		if (!Chain.ChargeBytes(Frame, Candidate.Output.Num(), OutError))
		{
			return false;
		}
		Reply = MoveTemp(Candidate);
		OutError.Reset();
		return true;
	}

	static FCallFrame* Current;
	IModHost& Host;
	const uint64 InstanceId;
	FActiveInstance& Instance;
	FFrameAllowance& Frame;
	FCallFrame* const Parent;
	FChainAllowance RootAllowance;
	FChainAllowance& Chain;
	const int32 Depth;
	const FCallbackKey* Binding = nullptr;
	const FActiveScope* SubscriptionWorld = nullptr;
	bool bInHost = false;
	bool bConsumed = false;
};

FCallFrame* FCallFrame::Current = nullptr;
} // namespace Private

/// A pinned state cannot be destroyed by a callback that closes its owner.
struct FEnvironment::FState
{
	IModHost* Host = nullptr;
	FString ModId;
	TArray<FClassDesc> Classes;
	TArray<Private::FPreparedClass> Bindings;
	TArray<TUniquePtr<Private::FExecutorLease>> Executors;
	TArray<TUniquePtr<Private::FActiveScope>> Scopes;
	TMap<uint64, Private::FActiveInstance> Instances;
	Private::FFrameAllowance FrameAllowance;
	int32 DispatchDepth = 0;
	bool bMutating = false;
	bool bClosing = false;
	bool bDrainPending = false;

	bool Freeze(const FProgramView& Program, FString& OutError)
	{
		if (!Private::HasIdentity(Program.ModId) || Program.Classes.Num() < 0 || Program.Files.Num() < 0 ||
		    (Program.Classes.Num() && !Program.Classes.GetData()) || (Program.Files.Num() && !Program.Files.GetData()))
		{
			OutError = TEXT("Invalid Mod program identity or borrowed storage.");
			return false;
		}
		ModId = Program.ModId;
		Classes.Append(Program.Classes.GetData(), Program.Classes.Num());
		TSet<FString> ClassIds;
		for (const FClassDesc& Class : Classes)
		{
			bool bDuplicate = false;
			ClassIds.Add(Class.ClassId, &bDuplicate);
			if (bDuplicate)
			{
				OutError = ModId + TEXT(": duplicate implementation identity ") + Class.ClassId;
				return false;
			}
			if (!Bindings.AddDefaulted_GetRef().Bind(Class, OutError))
			{
				return false;
			}
		}
		return true;
	}

	bool Prepare(const FProgramView& Program, FString& OutError)
	{
		FProgramView Frozen = Program;
		Frozen.Classes = Classes;
		TArray<Private::FExecutorInput> Inputs;
		if (!Private::GroupPrograms(Frozen, Inputs, OutError))
		{
			return false;
		}
		TMap<FExecutorId, IModExecutor*> Prepared;
		for (const auto& Input : Inputs)
		{
			auto& Lease = Executors.Add_GetRef(MakeUnique<Private::FExecutorLease>());
			if (!Lease->Prepare(Input.Id, Input.View(Frozen), OutError))
			{
				return false;
			}
			if (bClosing)
			{
				OutError = ModId + TEXT(": environment closed during preparation.");
				return false;
			}
			Prepared.Add(Input.Id, &Lease->Get());
		}
		for (auto& Binding : Bindings)
		{
			Binding.Executor = Prepared.FindChecked(Binding.Description->ExecutorId);
		}
		// Only approved bindings may supply relative scheduling constraints.
		for (FClassDesc& Class : Classes)
		{
			const IModExecutor& Executor = *Prepared.FindChecked(Class.ExecutorId);
			for (FCallbackDesc& Callback : Class.Callbacks)
			{
				FCallbackOrder Order;
				if (!Executor.GetCallbackOrder(Class.ClassId, Callback, Order) || bClosing ||
				    !Private::IsValidOrder(ModId, Callback.Stage, Order))
				{
					OutError = Class.ClassId + TEXT(": invalid callback order for ") + Callback.OperationId +
					           TEXT("/") + Callback.Stage;
					return false;
				}
				Callback.Order = MoveTemp(Order);
			}
		}
		return true;
	}

	bool CreateInstances(Private::FActiveScope& Scope, UObject& Outer, FString& OutError)
	{
		for (const Private::FPreparedClass& Binding : Bindings)
		{
			const FClassDesc& Class = *Binding.Description;
			if (Class.Scope != Scope.Kind)
			{
				continue;
			}
			const uint64 Id = Private::AllocateInstanceId();
			if (!Id)
			{
				OutError = TEXT("Mod instance identity space exhausted.");
				return false;
			}
			// Record ownership before calling out so rollback includes partial products.
			Scope.InstanceIds.Add(Id);
			auto& Instance = Instances.Add(Id);
			Instance.Class = &Binding;
			Instance.Scope = &Scope;
			if (!Binding.Executor->Create(Class, Id, Outer, Instance.Target, OutError) || !Instance.Target)
			{
				if (OutError.IsEmpty())
				{
					OutError = Class.ClassId + TEXT(": executor failed to create the declared entry.");
				}
				return false;
			}
			OutError.Reset();
			if (Scope.bRetiring || bClosing)
			{
				OutError = Class.ClassId + TEXT(": scope retired during activation.");
				return false;
			}
		}
		return true;
	}

	void Drain();
};

FEnvironment::FEnvironment() : State(MakeShared<FState>())
{
}

FEnvironment::~FEnvironment()
{
	Close();
}

bool FEnvironment::Open(const FProgramView& Program, IModHost& Host, FString& OutError)
{
	OutError.Reset();
	if (!IsInGameThread())
	{
		OutError = TEXT("ModEnv Open requires the Game Thread.");
		return false;
	}
	const TSharedPtr<FState> Pinned = State;
	if (Pinned->Host || Pinned->bMutating)
	{
		OutError = TEXT("Mod environment is already open or changing state.");
		return false;
	}
	Pinned->bMutating = true;
	ON_SCOPE_EXIT
	{
		Pinned->bMutating = false;
		Pinned->Drain();
	};
	Pinned->Host = &Host;
	if (!Pinned->Freeze(Program, OutError) || !Pinned->Prepare(Program, OutError))
	{
		Pinned->bClosing = true;
		Pinned->bDrainPending = true;
		return false;
	}
	return true;
}

bool FEnvironment::Dispatch(uint64 InstanceId, const FCall& Call, FReply& Reply, FString& OutError,
                            const FEventSubscription* Subscription)
{
	Reply = {};
	OutError.Reset();
	if (!IsInGameThread())
	{
		OutError = TEXT("ModEnv Dispatch requires the Game Thread.");
		return false;
	}
	const TSharedPtr<FState> Pinned = State;
	if (!Pinned->Host || Pinned->bClosing || Pinned->bMutating)
	{
		OutError = TEXT("Mod environment is unavailable for dispatch.");
		return false;
	}
	auto* Instance = Pinned->Instances.Find(InstanceId);
	if (!Instance || Instance->Scope->bRetiring)
	{
		OutError = TEXT("Unknown or retired Mod instance.");
		return false;
	}
	// Persistent receivers must also lose access when their listening World retires.
	const Private::FActiveScope* World = nullptr;
	if (Subscription)
	{
		for (const auto& Scope : Pinned->Scopes)
		{
			if (Scope->Kind == EScope::World && Scope->ScopeId == Subscription->WorldId &&
			    (Instance->Scope->Kind == EScope::GameInstance || Instance->Scope == Scope.Get()))
			{
				World = Scope.Get();
				break;
			}
		}
	}
	// No structural mutation is allowed while frames borrow instance map entries.
	++Pinned->DispatchDepth;
	ON_SCOPE_EXIT
	{
		--Pinned->DispatchDepth;
		Pinned->Drain();
	};
	Private::FCallFrame Frame(*Pinned->Host, InstanceId, *Instance, Pinned->FrameAllowance);
	return Frame.Run(Call, Reply, OutError, Subscription, World);
}

bool FEnvironment::Activate(EScope Scope, uint64 ScopeId, UObject& Outer, TArray<FInstanceInfo>& Out, FString& OutError)
{
	Out.Reset();
	OutError.Reset();
	if (!IsInGameThread() || !Private::IsValidScope(Scope))
	{
		OutError = TEXT("ModEnv activation requires a valid scope on the Game Thread.");
		return false;
	}
	const TSharedPtr<FState> Pinned = State;
	if (!Pinned->Host || Pinned->bClosing || Pinned->bMutating || Pinned->DispatchDepth)
	{
		OutError = TEXT("Mod environment is not available for activation.");
		return false;
	}
	for (const auto& Existing : Pinned->Scopes)
	{
		if (Existing->Kind == Scope && (Scope == EScope::GameInstance || Existing->ScopeId == ScopeId))
		{
			OutError = Pinned->ModId + TEXT(": duplicate scope activation.");
			return false;
		}
	}
	Pinned->bMutating = true;
	ON_SCOPE_EXIT
	{
		Pinned->bMutating = false;
		Pinned->Drain();
	};
	auto& Group = *Pinned->Scopes.Add_GetRef(MakeUnique<Private::FActiveScope>());
	Group.Kind = Scope;
	Group.ScopeId = ScopeId;
	if (!Pinned->CreateInstances(Group, Outer, OutError))
	{
		Group.bRetiring = true;
		Pinned->bDrainPending = true;
		return false;
	}
	Out.Reserve(Group.InstanceIds.Num());
	for (const uint64 Id : Group.InstanceIds)
	{
		const auto& Instance = Pinned->Instances.FindChecked(Id);
		Out.Add(FInstanceInfo{Id, *Instance.Class->Description, Instance.Target->GetReceiver()});
	}
	return true;
}

void FEnvironment::Deactivate(EScope Scope, uint64 ScopeId)
{
	if (!IsInGameThread())
	{
		UE_LOG(LogModEnv, Error, TEXT("ModEnv Deactivate requires the Game Thread."));
		return;
	}
	const TSharedPtr<FState> Pinned = State;
	for (const auto& Group : Pinned->Scopes)
	{
		if (Group->Kind == Scope && Group->ScopeId == ScopeId && !Group->bRetiring)
		{
			Group->bRetiring = true;
			Pinned->bDrainPending = true;
			break;
		}
	}
	Pinned->Drain();
}

void FEnvironment::Close()
{
	if (!IsInGameThread())
	{
		UE_LOG(LogModEnv, Error, TEXT("ModEnv Close requires the Game Thread."));
		return;
	}
	const TSharedPtr<FState> Pinned = State;
	if (!Pinned->Host || Pinned->bClosing)
	{
		return;
	}
	Pinned->bClosing = true;
	for (const auto& Group : Pinned->Scopes)
	{
		Group->bRetiring = true;
	}
	Pinned->bDrainPending = true;
	Pinned->Drain();
}

void FEnvironment::FState::Drain()
{
	// Close can originate in Prepare, Create, Dispatch, a host operation or another Close.
	// Only the outermost guard releases objects borrowed by those calls.
	if (!bDrainPending || bMutating || DispatchDepth != 0)
	{
		return;
	}
	bMutating = true;
	while (bDrainPending)
	{
		bDrainPending = false;
		for (int32 Index = Scopes.Num() - 1; Index >= 0; --Index)
		{
			auto& Group = *Scopes[Index];
			if (!Group.bRetiring)
			{
				continue;
			}
			for (int32 Item = Group.InstanceIds.Num() - 1; Item >= 0; --Item)
			{
				const uint64 Id = Group.InstanceIds[Item];
				auto Target = MoveTemp(Instances.FindChecked(Id).Target);
				Instances.Remove(Id);
				if (Target)
				{
					Target->Close();
				}
			}
			Scopes.RemoveAt(Index, 1, EAllowShrinking::No);
			if (bDrainPending)
			{
				// A destructor may have retired a later scope already passed in this sweep.
				break;
			}
		}
	}
	if (bClosing)
	{
		Bindings.Reset();
		while (!Executors.IsEmpty())
		{
			Executors.RemoveAt(Executors.Num() - 1, 1, EAllowShrinking::No);
		}
		Classes.Reset();
		ModId.Reset();
		Host = nullptr;
		bClosing = false;
	}
	bMutating = false;
}
} // namespace Mod::Env
