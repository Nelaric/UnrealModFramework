// Copyright (c) 2026 Nelaric Contributors
/** @file Dispatch.h
 * @brief Provides fixtures for Hook and Event dispatch cases.
 * @details Part of the TestSuite integration infrastructure.
 */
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
/// Type used for err in native integration cases.
using EErr = API::EError;
/// Type used for op in native integration cases.
using EOp = Extension::EOperation;
/// Type used for stage in native integration cases.
using EStage = Extension::EStage;
/// Type used for sub in native integration cases.
using FSub = Extension::FSubscription;
/// Type used for decision in native integration cases.
using FDecision = Extension::THookDecision<int32>;
/// Type used for core in native integration cases.
using FCore = Extension::TCoreResult<int32>;
/// Type used for next in native integration cases.
using FNext = Extension::TNext<int32>;
/** @brief Tests the hook for the tests.
 * @return Text result for test hook.
 */
inline const FName TestHook(TEXT("hook/testsuite/explicit"));
/** @brief Handles actor hook for the tests.
 * @return Text result for actor hook.
 */
inline const FName ActorHook(TEXT("hook/ue.common.modtestactor/change-value"));
/** @brief Handles actor event for the tests.
 * @return Text result for actor event.
 */
inline const FName ActorEvent(TEXT("event/ue.common.modtestactor/value-changed"));
/** @brief Handles queued event for the tests.
 * @return Text result for queued event.
 */
inline const FName QueuedEvent(TEXT("event/ue.common.modtestactor/value-queued"));
/** @brief Handles struct event for the tests.
 * @return Text result for struct event.
 */
inline const FName StructEvent(TEXT("event/ue.common.modtestactor/payload-changed"));
/** @brief Handles immediate event for the tests.
 * @return Text result for immediate event.
 */
inline const FName ImmediateEvent(TEXT("event/testsuite/immediate-removal"));
/** @brief Handles secured event for the tests.
 * @return Text result for secured event.
 */
inline const FName SecuredEvent(TEXT("event/testsuite/secured"));
/** @brief Handles object event for the tests.
 * @return Text result for object event.
 */
inline const FName ObjectEvent(TEXT("event/testsuite/object"));
/** @brief Handles queued object event for the tests.
 * @return Text result for queued object event.
 */
inline const FName QueuedObjectEvent(TEXT("event/testsuite/queued-object"));
/// Type used for actor type in native integration cases.
using FActorType = API::TBindingTraits<AModTestActor>;

/// Provides fixtures for Hook and Event dispatch cases.
struct INFRASTRUCTURE_API FDispatch
{
	/// World whose extension or API state is being accessed.
	FTestWorld World{true};
	/// Address of the bus accessed through the dispatch.
	UModExtensionSubsystem* Bus = nullptr;
	/// Address of the actor accessed through the dispatch.
	AModTestActor* Actor = nullptr;
	/// Stores the mod test participant used by the dispatch.
	UModTestParticipant* A = nullptr;
	/// Address of the b accessed through the dispatch.
	UModTestParticipant* B = nullptr;
	/// Address of the denied accessed through the dispatch.
	UModTestParticipant* Denied = nullptr;
	/// Address of the observer accessed through the dispatch.
	UModTestParticipant* Observer = nullptr;
	/// Records the hook endpoint selected for the dispatch.
	Extension::FEndpoint HookEndpoint;
	/// Records the cores selected for the dispatch.
	int32 Cores = 0;
	/// Flag consulted when handling trace core in the dispatch.
	bool bTraceCore = true;
	/// Collection of trace tracked by the dispatch.
	TArray<FString> Trace;
	/// Lookup table for signatures maintained by the dispatch.
	TMap<FName, FString> Signatures;
	/** @brief Opens the test used by the dispatch.
	 * @param Test Test supplied for the current operation.
	 * @param AdditionalHook Additional hook supplied for the current operation.
	 * @return Whether the dispatch accepted the requested operation.
	 */
	bool Open(FAutomationTestBase& Test, FName AdditionalHook = NAME_None);
	/** @brief Handles call for the dispatch.
	 * @param Value Input supplied for native integration cases.
	 * @param Id Identifier used to select the ID.
	 * @return Hook result result for call.
	 */
	Extension::THookResult<int32> Call(int32 Value = 10, FName Id = TestHook);
	/** @brief Adds the owner in the dispatch.
	 * @param Owner Owner whose lifetime or scope governs the operation.
	 * @param Id Identifier used to select the ID.
	 * @param Key Key used to identify the entry within the current scope.
	 * @param Stage Dispatch stage at which the callback or action applies.
	 * @param Op Op supplied for the current operation.
	 * @param Calls Calls supplied for the current operation.
	 * @param Order Order supplied for the current operation.
	 * @param Target Target supplied for the current operation.
	 * @param Identity Identity supplied for the current operation.
	 * @tparam T Value type carried or operated on by this template.
	 * @return Result containing the sub or an API error.
	 */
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
	/** @brief Handles hook for the dispatch.
	 * @param Owner Owner whose lifetime or scope governs the operation.
	 * @param Key Key used to identify the entry within the current scope.
	 * @param Stage Dispatch stage at which the callback or action applies.
	 * @param Fn Callback used to handle fn during the operation.
	 * @param Op Op supplied for the current operation.
	 * @param Order Order supplied for the current operation.
	 * @param Id Identifier used to select the ID.
	 * @return Result containing the sub or an API error.
	 */
	TModResult<FSub> Hook(UModTestParticipant& Owner, FName Key, EStage Stage, TFunction<FDecision(int32)> Fn,
	                      EOp Op = EOp::None, Extension::FOrder Order = {}, FName Id = TestHook)
	{
		Extension::THandlerCalls<int32> Calls;
		Calls.Hook = MoveTemp(Fn);
		return Add(Owner, Id, Key, Stage, Op, MoveTemp(Calls), MoveTemp(Order));
	}
	/** @brief Handles on for the dispatch.
	 * @param Owner Owner whose lifetime or scope governs the operation.
	 * @param Key Key used to identify the entry within the current scope.
	 * @param Fn Callback used to handle fn during the operation.
	 * @param Order Order supplied for the current operation.
	 * @return Result containing the sub or an API error.
	 */
	TModResult<FSub> On(UModTestParticipant& Owner, FName Key, TFunction<FCore(int32, const FNext&)> Fn,
	                    Extension::FOrder Order = {})
	{
		Extension::THandlerCalls<int32> Calls;
		Calls.Wrap = MoveTemp(Fn);
		return Add(Owner, TestHook, Key, EStage::On, EOp::Wrap, MoveTemp(Calls), MoveTemp(Order));
	}
	/** @brief Replaces the owner for the dispatch.
	 * @param Owner Owner whose lifetime or scope governs the operation.
	 * @param Key Key used to identify the entry within the current scope.
	 * @param Fn Callback used to handle fn during the operation.
	 * @return Result containing the sub or an API error.
	 */
	TModResult<FSub> Replace(UModTestParticipant& Owner, FName Key, TFunction<FCore(int32)> Fn)
	{
		Extension::THandlerCalls<int32> Calls;
		Calls.Replace = MoveTemp(Fn);
		return Add(Owner, TestHook, Key, EStage::On, EOp::Replace, MoveTemp(Calls));
	}
	/** @brief Handles listen for the dispatch.
	 * @param Owner Owner whose lifetime or scope governs the operation.
	 * @param Id Identifier used to select the ID.
	 * @param Key Key used to identify the entry within the current scope.
	 * @param Callback Callback invoked for the current operation.
	 * @param Order Order supplied for the current operation.
	 * @param Target Target supplied for the current operation.
	 * @param Identity Identity supplied for the current operation.
	 * @tparam T Value type carried or operated on by this template.
	 * @tparam Fn Fn type or value selected by the caller.
	 * @return Result containing the sub or an API error.
	 */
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
	/** @brief Emits the ID for the dispatch.
	 * @param Id Identifier used to select the ID.
	 * @param Value Input supplied for native integration cases.
	 * @param Source Source supplied for the current operation.
	 * @tparam T Value type carried or operated on by this template.
	 * @return Err result for emit.
	 */
	template <class T> EErr Emit(FName Id, T Value, UObject* Source = nullptr)
	{
		Extension::FEndpoint Endpoint;
		return Bus->EmitScalar(Source ? *Source : *Actor, Id, Endpoint, Value);
	}
};
} // namespace Mod::Tests
