// Copyright (c) 2026 Nelaric Contributors
/** @file ModBPInternal.h
 * @brief Class admission and ownership shared by the Blueprint executor and
 * dispatcher.
 */
#pragma once

#include "ModBPHost.h"
#include "ModInstance.h"
#include "UObject/StrongObjectPtr.h"

namespace Mod::Loader
{
struct FMountedPackage;
}

/// Private, game-thread-only Blueprint admission state.
namespace Mod::BP
{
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

/** @brief Checks a Blueprint entry before loading any class.
 * @param Package Mounted archive defining the package root and asset set.
 * @param Description Declared class path, SDK parent and expected scope.
 * @param OutError Reason for rejecting the declaration on failure.
 * @return True for a canonical entry matching its parent, registry and
 * dependencies.
 */
bool AdmitEntry(const Loader::FMountedPackage& Package, const Env::FClassDesc& Description, FString& OutError);
/** @brief Loads an admitted class without creating a receiver.
 * @param Description Approved declaration and its advertised callback list.
 * @param Out Receives a strong class reference and verified overrides only
 * on success.
 * @param OutError First load, reference or signature mismatch on failure.
 * @pre AdmitEntry succeeded and the executor still holds the package lease.
 * @return True if the native parent and all callback bindings match.
 */
bool PrepareClass(const Env::FClassDesc& Description, FPreparedClass& Out, FString& OutError);
/** @brief Compares a callback with an incoming dispatch identity.
 * @param Binding Published tuple to match.
 * @param Operation Stable operation identifier.
 * @param Signature Signature required by the caller.
 * @param Stage Callback phase of the incoming dispatch.
 * @return True when all three strings match case-sensitively.
 */
bool Matches(const Env::FCallbackDesc& Binding, const FString& Operation, const FString& Signature,
             const FString& Stage);
/** @brief Reconciles the actual script functions with the declared
 * callbacks.
 * @param Overrides Resolved class bindings with weak function references.
 * @param Callbacks Manifest entries for the same class.
 * @return True for a one-to-one match with all functions still live.
 */
bool MatchesOverrides(TConstArrayView<FOverride> Overrides, TConstArrayView<Env::FCallbackDesc> Callbacks);
/** @brief Wraps the receiver created in the current host activation.
 * @param Object Transient UObject with its verified class and scope outer.
 * @param Prepared Class snapshot supplying the receiver's overrides.
 * @param Package Mounted identity for lifecycle notifications.
 * @return An owned instance pinning the receiver until Close.
 */
TUniquePtr<Env::IModInstance> MakeInstance(UObject& Object, const FPreparedClass& Prepared,
                                           const Loader::FMountedPackage& Package);
} // namespace Mod::BP
