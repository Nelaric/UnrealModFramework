// Copyright (c) 2026 Nelaric Contributors
/** @file ModGameInstanceSession.h
 * @brief Owns admitted packages and persistent Mod instances in ModAPI.
 */
#pragma once

#include "ModInstance.h"
#include "ModLoader.h"
#include "UObject/StrongObjectPtr.h"

class UGameInstance;
namespace Mod::Extension
{
class FNativeGameInstance;
} // namespace Mod::Extension

/// Owns admitted packages and extension instances for a GameInstance.
struct FModExtensionSession
{
	/// Holds a loaded class and its optional persistent lifecycle object.
	struct FObject
	{
		/// Retains the most-derived class for each enabled object.
		TStrongObjectPtr<UClass> Class;
		/// Persistent instance for lifecycle classes. Behavior objects are per World.
		TStrongObjectPtr<UModInstance> Lifecycle;
	};

	/// Retains one admitted Mod's Unreal objects and native session.
	struct FMod
	{
		/// Validated leaf classes in package-declared order.
		TArray<FObject> Objects;
		/// Keeps the native library resident for all Worlds using this session.
		TSharedPtr<Mod::Extension::FNativeGameInstance> Native;
	};

	/// Releases extension instances before dropping the package lease.
	~FModExtensionSession();
	/** @brief Admits packages and starts their persistent extension instances.
	 * @param Game GameInstance that owns the session.
	 * @param Selection Package constraints used to resolve the startup order.
	 * @param Grants Capability overrides indexed by Mod ID.
	 * @param Error Receives the startup diagnostic on failure.
	 * @return True when the selected packages and their instances are ready.
	 */
	bool Start(UGameInstance& Game, const Mod::Loader::FPackageSelection& Selection,
	           const TMap<FString, TSet<FName>>& Grants, FString& Error);
	/** @brief Checks whether a World can reuse this GameInstance session.
	 * @param Selection Package constraints requested by the World.
	 * @param Grants Requested capability overrides indexed by Mod ID.
	 * @param Error Receives the reason the session cannot be reused.
	 * @return True when the existing package set and grants satisfy the request.
	 */
	bool Matches(const Mod::Loader::FPackageSelection& Selection, const TMap<FString, TSet<FName>>& Grants,
	             FString& Error) const;
	/// Tears down persistent extension instances in reverse startup order.
	void ReleaseInstances();

	/** @brief Checks the GUID binding and rejects unsupported native targets
	 * before activation or login.
	 * @param Package Archive already admitted by ModLoader.
	 * @return True when the package and its gameplay release are valid for this
	 * host.
	 */
	static bool SupportsPackage(const Mod::Loader::FMountedPackage& Package);

	/// Lease that keeps the admitted package set valid for this session.
	TSharedPtr<const Mod::Loader::FPackageSessionLease> Admission;
	/// Permission restrictions indexed by the associated Mod ID.
	TMap<FString, TOptional<TSet<FName>>> GrantRestrictions;
	/// Mounted packages retained for the duration of the session.
	TArray<TSharedPtr<const Mod::Loader::FMountedPackage>> Packages;
	/// Persistent extension instances in package startup order.
	TArray<FMod> Mods;
	/// Retains the first startup failure for later Worlds in this GameInstance.
	FString StartupError;
	/// Set by the host once all persistent startup callbacks have returned.
	bool bReady = false;

private:
	/** @brief Starts native and persistent UE instances for pinned packages.
	 * @param Game Game instance that owns the persistent Mod instances.
	 * @param Results Load outcomes used to identify the pinned packages.
	 * @param Error Receives the startup diagnostic on failure.
	 * @pre Packages and grants are admitted. The host keeps this session alive.
	 * @return True if startup completes for all pinned packages.
	 * @failure Stops at the first failed startup. ReleaseInstances clears
	 * objects and native sessions retained so far.
	 */
	bool StartPersistentMods(UGameInstance& Game, TConstArrayView<Mod::Loader::FLoadResult> Results, FString& Error);
};
