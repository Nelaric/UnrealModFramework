// Copyright (c) 2026 Nelaric Contributors
/** @file ModGameInstanceSession.h
 * @brief Owns admitted packages and persistent Mod instances in ModAPI.
 */
#pragma once

#include "ModLoader.h"

class UGameInstance;
namespace Mod::API
{
class FRegistry;
}
namespace Mod::Extension
{
class FModProgram;
class FServiceDirectory;
} // namespace Mod::Extension

/// Owns admitted packages and extension instances for a GameInstance.
struct FModExtensionSession : TSharedFromThis<FModExtensionSession>
{
	/// Releases extension instances before dropping the package lease.
	~FModExtensionSession();
	/** @brief Admits packages and starts their persistent extension instances.
	 * @param Game GameInstance that owns the session.
	 * @param Registry The owning host's live catalog, including during
	 * subsystem initialization.
	 * @param Selection Package constraints used to resolve the startup order.
	 * @param Grants Capability overrides indexed by Mod ID.
	 * @param Error Receives the startup diagnostic on failure.
	 * @return True when the selected packages and their instances are ready.
	 */
	bool Start(UGameInstance& Game, Mod::API::FRegistry& Registry, const Mod::Loader::FPackageSelection& Selection,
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

	/** @brief Checks the GUID binding and published release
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
	TArray<TSharedPtr<Mod::Extension::FModProgram>> Mods;
	/** @brief Per-session directory and completion queue, indexed by World ID
	 * for map-local offers.
	 */
	TSharedPtr<Mod::Extension::FServiceDirectory> Services;
	/// Retains the first startup failure for later Worlds in this GameInstance.
	FString StartupError;
	/// Set by the host once all persistent startup callbacks have returned.
	bool bReady = false;

private:
	/** @brief Starts one environment per selected Mod for pinned packages.
	 * @param Game Game instance that owns the persistent Mod instances.
	 * @param Registry Borrowed only while admitting the selected programs.
	 * @param Error Receives the startup diagnostic on failure.
	 * @pre Packages and grants are admitted. The host keeps this session alive.
	 * @return True if startup completes for all pinned packages.
	 * @failure Stops at the first failed startup. ReleaseInstances clears
	 * environments retained so far.
	 */
	bool StartPersistentMods(UGameInstance& Game, Mod::API::FRegistry& Registry, FString& Error);
};
