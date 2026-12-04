// Copyright (c) 2026 Nelaric Contributors
#pragma once
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "ModExtensionSubsystem.h"
#include "ModTestActor.h"
#include "ModTestParticipant.h"
#include "ModTestRegistry.h"
#include "ModTestSave.h"
#include "UnitTests.modviews.h"

namespace Mod::Tests
{
using EErr = API::EError;
using EOp = Extension::EOperation;
using EStage = Extension::EStage;
using FSub = Extension::FSubscription;
using FDecision = Extension::THookDecision<int32>;
using FCore = Extension::TCoreResult<int32>;
using FNext = Extension::TNext<int32>;
inline const FName TestHook(TEXT("hook/testsuite/explicit"));
inline const FName ActorHook(TEXT("hook/ue.common.modtestactor/change-value"));
inline const FName ActorEvent(TEXT("event/ue.common.modtestactor/value-changed"));
inline const FName QueuedEvent(TEXT("event/ue.common.modtestactor/value-queued"));
inline const FName StructEvent(TEXT("event/ue.common.modtestactor/payload-changed"));
inline const FName ImmediateEvent(TEXT("event/testsuite/immediate-removal"));
inline const FName SecuredEvent(TEXT("event/testsuite/secured"));
inline const FName ObjectEvent(TEXT("event/testsuite/object"));
inline const FName QueuedObjectEvent(TEXT("event/testsuite/queued-object"));
using FActorType = API::TBindingTraits<AModTestActor>;

struct INFRASTRUCTURE_API FDispatch
{
	FTestWorld World{true};
	UModExtensionSubsystem* Bus = nullptr;
	AModTestActor* Actor = nullptr;
	UModTestParticipant* A = nullptr;
	UModTestParticipant* B = nullptr;
	UModTestParticipant* Denied = nullptr;
	UModTestParticipant* Observer = nullptr;
	Extension::FEndpoint HookEndpoint;
	int32 Cores = 0;
	bool bTraceCore = true;
	TArray<FString> Trace;
	TMap<FName, FString> Signatures;
	bool Open(FAutomationTestBase& Test, FName AdditionalHook = NAME_None);
	Extension::THookResult<int32> Call(int32 Value = 10, FName Id = TestHook);
	template <class T>
	TModResult<FSub> Add(UModTestParticipant& Owner, FName Id, FName Key, EStage Stage, EOp Op,
	                     Extension::THandlerCalls<T> Calls, Extension::FOrder Order = {}, UObject* Target = nullptr,
	                     TSharedPtr<const void> Identity = {})
	{
		Extension::FHandler H;
		H.Key = Key;
		H.Stage = Stage;
		H.Operations = Op;
		H.Target = Target ? Target : Actor;
		H.Order = MoveTemp(Order);
		H.Identity = MoveTemp(Identity);
		H.SetCalls<T>(MoveTemp(Calls));
		return Bus->Register(Owner, Id, Signatures.FindRef(Id), MoveTemp(H));
	}
	TModResult<FSub> Hook(UModTestParticipant& Owner, FName Key, EStage Stage, TFunction<FDecision(int32)> Fn,
	                      EOp Op = EOp::None, Extension::FOrder Order = {}, FName Id = TestHook)
	{
		Extension::THandlerCalls<int32> Calls;
		Calls.Hook = MoveTemp(Fn);
		return Add(Owner, Id, Key, Stage, Op, MoveTemp(Calls), MoveTemp(Order));
	}
	TModResult<FSub> On(UModTestParticipant& Owner, FName Key, TFunction<FCore(int32, const FNext&)> Fn,
	                    Extension::FOrder Order = {})
	{
		Extension::THandlerCalls<int32> Calls;
		Calls.Wrap = MoveTemp(Fn);
		return Add(Owner, TestHook, Key, EStage::On, EOp::Wrap, MoveTemp(Calls), MoveTemp(Order));
	}
	TModResult<FSub> Replace(UModTestParticipant& Owner, FName Key, TFunction<FCore(int32)> Fn)
	{
		Extension::THandlerCalls<int32> Calls;
		Calls.Replace = MoveTemp(Fn);
		return Add(Owner, TestHook, Key, EStage::On, EOp::Replace, MoveTemp(Calls));
	}
	template <class T = int32, class Fn>
	TModResult<FSub> Listen(UModTestParticipant& Owner, FName Id, FName Key, Fn&& Callback,
	                        Extension::FOrder Order = {}, UObject* Target = nullptr,
	                        TSharedPtr<const void> Identity = {})
	{
		Extension::THandlerCalls<T> Calls;
		Calls.Event = Forward<Fn>(Callback);
		return Add(Owner, Id, Key, EStage::Event, EOp::None, MoveTemp(Calls), MoveTemp(Order), Target,
		           MoveTemp(Identity));
	}
	template <class T> EErr Emit(FName Id, T Value, UObject* Source = nullptr)
	{
		Extension::FEndpoint Endpoint;
		return Bus->EmitScalar(Source ? *Source : *Actor, Id, Endpoint, Value);
	}
};
} // namespace Mod::Tests
