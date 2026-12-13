// Copyright (c) 2026 Nelaric Contributors
/** @file ModBPInternal.h
 * @brief Class admission and ownership shared by the Blueprint executor and dispatcher.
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

/// Reject foreign paths, unknown parents and incompatible registry data before loading any class.
bool AdmitEntry(const Loader::FMountedPackage& Package, const Env::FClassDesc& Description, FString& OutError);
/// Load an admitted class without creating an instance. Only writes Out on success.
bool PrepareClass(const Env::FClassDesc& Description, FPreparedClass& Out, FString& OutError);
/// Compare all three case-sensitive fields of an incoming binding.
bool Matches(const Env::FCallbackDesc& Binding, const FString& Operation, const FString& Signature, const FString& Stage);
/// Require a one-to-one match with the published script implementations.
bool MatchesOverrides(TConstArrayView<FOverride> Overrides, TConstArrayView<Env::FCallbackDesc> Callbacks);
/// Create an instance for the host-owned scope. The returned instance pins its own UObject until Close.
TUniquePtr<Env::IModInstance> MakeInstance(UObject& Object, const FPreparedClass& Prepared,
                                         const Loader::FMountedPackage& Package);
} // namespace Mod::BP
