// Copyright (c) 2026 Nelaric Contributors
// Routes hooks and events through stable World subscription snapshots.
#include "ModExtensionSubsystem.h"

#include "Engine/World.h"
#include "Misc/ScopeExit.h"
#include "ModExtensionWorld.h"
#include "ModInstance.h"

using namespace Mod::Extension;
using Mod::API::EError;
using FWorldState = FModExtensionWorld;
using EPhase = FWorldState::EPhase;

namespace
{
TSharedPtr<FWorldState> FindCachedWorld(UWorld* World, FName Id, FEndpoint& Endpoint)
{
	if (World == Endpoint.World.Get() && Id == Endpoint.Id)
	{
		if (auto Cached = Endpoint.State.Pin())
		{
			return Cached;
		}
	}
	Endpoint = {};
	return nullptr;
}

template <class T> THookResult<T> RunCore(T Value, TFunctionRef<TCoreResult<T>(T)> Core)
{
	const auto Result = Core(Value);
	return {Result.Value, Result.Error, false, Result.bCommitted};
}
} // namespace

template <class T>
THookResult<T> UModExtensionSubsystem::InvokeScalar(UObject& Source, FName Id, FEndpoint& Endpoint, T Value,
                                                    TFunctionRef<TCoreResult<T>(T)> Core,
                                                    TFunctionRef<bool(T)> ValidateInput,
                                                    TFunctionRef<bool(T)> ValidateResult)
{
	if (!IsInGameThread())
	{
		return {T{}, EError::WrongThread};
	}
	if (!IsValid(&Source))
	{
		return {T{}, EError::ObjectUnavailable};
	}
	UWorld* World = Source.GetWorld();
	if (World && World->bIsTearingDown)
	{
		return {T{}, EError::BindingExpired};
	}
	auto WorldState = FindCachedWorld(World, Id, Endpoint);
	if (!WorldState)
	{
		const auto* Host = World ? World->GetSubsystem<UModExtensionSubsystem>() : nullptr;
		WorldState = Host ? Host->State : nullptr;
	}
	if (WorldState && (WorldState->Phase == EPhase::Draining || WorldState->Phase == EPhase::Closed))
	{
		return {T{}, EError::BindingExpired};
	}
	if (!WorldState || WorldState->Phase == EPhase::New)
	{
		return RunCore(Value, Core);
	}
	if (WorldState->Phase != EPhase::Ready)
	{
		return {T{}, EError::NotReady};
	}
	auto Channel = Endpoint.Channel.Pin();
	if (!Channel)
	{
		Channel = WorldState->FindChannel(Id);
		Endpoint = {World, Channel, WorldState, Id};
	}
	if (!Channel || Channel->GetDefinition().Kind != EKind::Hook)
	{
		return {T{}, EError::NotRegistered};
	}
	if (Channel->GetDefinition().Scalar != ScalarType<T>())
	{
		return {T{}, EError::SignatureMismatch};
	}
	if (!WorldState->CanDispatch(Channel->GetDefinition()))
	{
		return RunCore(Value, Core);
	}
	++WorldState->DispatchDepth;
	ON_SCOPE_EXIT
	{
		WorldState->FinishDispatch();
	};
	if constexpr (std::is_same_v<T, FPayload>)
	{
		const auto& Payload = Channel->GetDefinition().Payload;
		if (!Payload.Matches(Value, World))
		{
			return {T{}, EError::SignatureMismatch};
		}
		return Channel->Invoke<T>(
		    Source, Value, Core, [&](const T& Input) { return Payload.Matches(Input, World) && ValidateInput(Input); },
		    [&](const T& Result) { return Payload.Matches(Result, World) && ValidateResult(Result); });
	}
	return Channel->Invoke<T>(Source, Value, Core, ValidateInput, ValidateResult);
}

template <class T> EError UModExtensionSubsystem::EmitScalar(UObject& Source, FName Id, FEndpoint& Endpoint, T Value)
{
	if (!IsInGameThread())
	{
		return EError::WrongThread;
	}
	UWorld* World = IsValid(&Source) ? Source.GetWorld() : nullptr;
	auto WorldState = FindCachedWorld(World, Id, Endpoint);
	if (!WorldState)
	{
		const auto* Host = World ? World->GetSubsystem<UModExtensionSubsystem>() : nullptr;
		WorldState = Host ? Host->State : nullptr;
	}
	if (!WorldState || WorldState->Phase != EPhase::Ready)
	{
		return EError::NotReady;
	}
	auto Channel = Endpoint.Channel.Pin();
	if (!Channel)
	{
		Channel = WorldState->Channels.FindRef(Id);
		Endpoint = {World, Channel, WorldState, Id};
	}
	if (!Channel || Channel->GetDefinition().Kind != EKind::Event)
	{
		return EError::NotRegistered;
	}
	const auto& Definition = Channel->GetDefinition();
	if (Definition.Scalar != ScalarType<T>())
	{
		return EError::SignatureMismatch;
	}
	const auto* Mod = Cast<UModInstance>(&Source);
	if (!WorldState->CanDispatch(Definition) ||
	    (Mod && (!WorldState->Owns(*Mod) || Definition.PublishPermission.IsNone() ||
	             !WorldState->HasGrant(Mod->GetModId(), Definition.PublishPermission))))
	{
		return EError::PermissionDenied;
	}
	if constexpr (std::is_same_v<T, FPayload>)
	{
		if (!Definition.Payload.Matches(Value, World))
		{
			return EError::SignatureMismatch;
		}
	}
	else if constexpr (std::is_floating_point_v<T>)
	{
		if (!FMath::IsFinite(Value))
		{
			return EError::InvalidArgument;
		}
	}
	if (Definition.bQueued)
	{
		// LIFETIME: Queue a weak source and revalidate a borrowed object
		// payload when dispatch runs on a later World tick.
		constexpr int32 Capacity = 256;
		if (WorldState->QueuedEvents.Num() >= Capacity)
		{
			return EError::QueueFull;
		}
		WorldState->QueuedEvents.Add(
		    [Channel, WeakState = TWeakPtr<FModExtensionWorld>(WorldState),
		     WeakSource = TWeakObjectPtr<UObject>(&Source), Value]()
		    {
			    const auto Active = WeakState.Pin();
			    if (auto* LiveSource = WeakSource.Get())
			    {
				    const auto& Event = Channel->GetDefinition();
				    const auto* Publisher = Cast<UModInstance>(LiveSource);
				    if (!Active || Active->Phase != EPhase::Ready || !Active->CanDispatch(Event) ||
				        LiveSource->GetWorld() != Active->World.Get() ||
				        (Publisher && (!Active->Owns(*Publisher) || Event.PublishPermission.IsNone() ||
				                       !Active->HasGrant(Publisher->GetModId(), Event.PublishPermission))))
				    {
					    return;
				    }
				    if constexpr (std::is_same_v<T, FPayload>)
				    {
					    if (!Channel->GetDefinition().Payload.Matches(Value, LiveSource->GetWorld()))
					    {
						    return;
					    }
				    }
				    Channel->Emit(*LiveSource, Value);
			    }
		    });
		return EError::None;
	}
	++WorldState->DispatchDepth;
	ON_SCOPE_EXIT
	{
		WorldState->FinishDispatch();
	};
	return Channel->Emit(Source, Value);
}

// Keep the exported scalar specializations in one translation unit.
#define UMF_INSTANTIATE_EXTENSION(Scalar)                                                                              \
	template MODENV_API THookResult<Scalar> UModExtensionSubsystem::InvokeScalar(                                      \
	    UObject&, FName, FEndpoint&, Scalar, TFunctionRef<TCoreResult<Scalar>(Scalar)>, TFunctionRef<bool(Scalar)>,    \
	    TFunctionRef<bool(Scalar)>);                                                                                   \
	template MODENV_API EError UModExtensionSubsystem::EmitScalar(UObject&, FName, FEndpoint&, Scalar)

UMF_INSTANTIATE_EXTENSION(float);
UMF_INSTANTIATE_EXTENSION(double);
UMF_INSTANTIATE_EXTENSION(int32);
UMF_INSTANTIATE_EXTENSION(int64);
UMF_INSTANTIATE_EXTENSION(bool);
UMF_INSTANTIATE_EXTENSION(uint8);
UMF_INSTANTIATE_EXTENSION(FPayload);
#undef UMF_INSTANTIATE_EXTENSION

bool FModExtensionWorld::CanDispatch(const FDefinition& Definition) const
{
	const UWorld* Current = World.Get();
	return Current && !Current->bIsTearingDown && (!Definition.bAuthorityOnly || Current->GetNetMode() != NM_Client);
}

bool FModExtensionWorld::RefreshSnapshots(FString& Error)
{
	TArray<FName> Keys;
	Channels.GetKeys(Keys);
	Keys.Sort(FNameLexicalLess());
	for (const FName Id : Keys)
	{
		const auto& Channel = Channels.FindChecked(Id);
		if (!Channel->Build(Error))
		{
			for (const auto& Pending : Channels)
			{
				Pending.Value->Discard();
			}
			bSubscriptionsNeedPublishing = false;
			return false;
		}
	}
	// During preparation service binding and the expected digest can still
	// reject the entire plan. Prepare promotes every channel in one pass.
	if (Phase == EPhase::Ready)
	{
		for (const auto& Entry : Channels)
		{
			Entry.Value->Publish();
		}
	}
	bSubscriptionsNeedPublishing = false;
	return true;
}

void FModExtensionWorld::DispatchQueuedEvents()
{
	constexpr int32 PerTickBudget = 64;
	const int32 Count = FMath::Min(PerTickBudget, QueuedEvents.Num());
	if (Count == 0 || Phase != EPhase::Ready || DispatchDepth != 0)
	{
		return;
	}
	TArray<TUniqueFunction<void()>, TInlineAllocator<PerTickBudget>> Batch;
	for (int32 Index = 0; Index < Count; ++Index)
	{
		Batch.Add(MoveTemp(QueuedEvents[Index]));
	}
	QueuedEvents.RemoveAt(0, Count, EAllowShrinking::No);
	for (auto& Dispatch : Batch)
	{
		if (Phase != EPhase::Ready)
		{
			break;
		}
		++DispatchDepth;
		Dispatch();
		FinishDispatch();
	}
}

void FModExtensionWorld::FinishDispatch()
{
	check(DispatchDepth > 0);
	// INVARIANT: The outermost frame owns publication and teardown.
	// Active callbacks keep their channel snapshots until it returns.
	if (--DispatchDepth != 0)
	{
		return;
	}
	if (Phase == EPhase::Draining)
	{
		Drain();
		return;
	}
	++DispatchDepth;
	FlushRemovedAnchors();
	--DispatchDepth;
	if (Phase == EPhase::Draining)
	{
		Drain();
	}
	else if (Phase == EPhase::Ready)
	{
		FString Error;
		if (bSubscriptionsNeedPublishing && !RefreshSnapshots(Error))
		{
			UE_LOG(LogModExtensionWorld, Error, TEXT("%s"), *Error);
		}
	}
}
