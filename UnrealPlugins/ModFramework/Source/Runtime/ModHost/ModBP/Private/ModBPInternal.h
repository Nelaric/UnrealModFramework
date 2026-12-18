// Copyright (c) 2026 Nelaric Contributors
/** @file ModBPInternal.h
 * @brief Class admission and ownership shared by the Blueprint executor and
 * dispatcher.
 */
#pragma once

#include "ModSdkBindings.h"
#include "ModInstance.h"
#include "UObject/StrongObjectPtr.h"

/// Private, game-thread-only Blueprint admission state.
namespace Mod::BP
{
/// Stable ID of the reflected class executor.
inline const Env::FExecutorId ExecutorId(TEXT("Blueprint"));
/// Exact published binding. The entry comes only from the native SDK catalog.
struct FOverride
{
	/// Owned operation, signature and phase.
	Env::FCallbackDesc Callback;
	/// Script override on the prepared class, invalidated by reinstancing.
	TWeakObjectPtr<UFunction> Function;
};

/// Snapshot retained by the executor until all instances have closed.
struct FPreparedClass
{
	/// Owned copy of the host-approved declaration.
	Env::FClassDesc Description;
	/// Strong reference held across GC between Prepare and Create.
	TStrongObjectPtr<UClass> Class;
	/// Only declared and implemented automatic entries.
	TArray<FOverride> Overrides;
};

/** @brief Reject foreign paths, unknown parents and incompatible registry
 * data before loading any class.
 * @param Package Mounted package that must own the generated class.
 * @param Description Proposed Blueprint implementation and its parent.
 * @param OutError Receives a diagnostic if the operation fails.
 * @return True if the entry is eligible for class preparation.
 */
bool AdmitEntry(const Env::FProgramAssets& Package, const Env::FClassDesc& Description, FString& OutError);
/** @brief Load an admitted class without creating an instance. Only writes
 * Out on success.
 * @param Description Admitted class and its declared overrides.
 * @param Out Receives the class and validated callback bindings.
 * @param OutError Receives a diagnostic if the operation fails.
 * @return True if the class loaded and its overrides match the SDK.
 */
bool PrepareClass(const Env::FClassDesc& Description, FPreparedClass& Out, FString& OutError);
/** @brief Compare all three case-sensitive fields of an incoming binding.
 * @param Binding Approved callback to compare.
 * @param Operation Incoming operation identifier.
 * @param Signature Expected parameter projection.
 * @param Stage Incoming callback stage.
 * @return True only when the three identifiers match exactly.
 */
bool Matches(const Env::FCallbackDesc& Binding, const FString& Operation, const FString& Signature,
             const FString& Stage);
/** @brief Require a one-to-one match with the published script
 * implementations.
 * @param Overrides Script implementations exposed by the generated class.
 * @param Callbacks Approved callback declarations from the package.
 * @return True if each implementation has one matching declaration.
 */
bool MatchesOverrides(TConstArrayView<FOverride> Overrides, TConstArrayView<Env::FCallbackDesc> Callbacks);
/** @brief Create an instance for the host-owned scope. The returned instance
 * pins its own UObject until Close.
 * @param Object Live Blueprint receiver created by the host.
 * @param Prepared Verified class and dispatch metadata for the receiver.
 * @param Notification Load status copied from the host.
 * @return An executor instance bound to the supplied receiver.
 */
TUniquePtr<Env::IModInstance> MakeInstance(UObject& Object, const FPreparedClass& Prepared,
                                           const FModLoadNotification& Notification);
} // namespace Mod::BP
