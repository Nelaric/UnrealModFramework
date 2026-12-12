// Copyright (c) 2026 Nelaric Contributors
/** @file ProfilePlan.h
 * @brief Resolves installed versions for ModManagement activation.
 */
#pragma once

#include "ModLoader.h"
#include "ProfileStore.h"

/// A resolved plan owns metadata only. The loader owns all live mounts.
namespace Mod::Management::Profiles
{
/// Joins the selected installation with its inspected package.
struct FPlanItem
{
	/// Path, acquisition source and version for the UI.
	FModInstallation Installation;

	/// Manifest used for dependency resolution and revision comparison.
	Loader::FMountedPackage Package;
};

/// Complete game-thread selection, ordered by ModLoader.
struct FPlan
{
	/// Dependencies precede their consumers.
	TArray<FPlanItem> Items;

	/** @brief Gets a selected package by canonical key.
	 * @param Id GUID digits or a legacy loader key.
	 * @return Borrowed item or null if not selected.
	 */
	const FPlanItem* Find(const FString& Id) const;

	/** @brief Copies the portable inventory portion of this plan.
	 * @return Selected installations in dependency order.
	 */
	TArray<FModInstallation> Selected() const;

	/** @brief Restricts the host policy to this exact plan.
	 * @param Policy Host policy used for resolution, narrowed in place.
	 * @pre The plan was resolved against this policy.
	 */
	void Narrow(Loader::FLoadPolicy& Policy) const;
};

/** @brief Converts a valid GUID to its canonical loader key.
 * @param Guid Identity of a v6 release.
 * @return The 32 lowercase digits.
 */
FString ModKey(FGuid Guid);

/** @brief Compares canonical numeric package versions without overflow.
 * @param Left First version.
 * @param Right Second version.
 * @return True if Left is newer than Right.
 */
bool IsNewer(const FString& Left, const FString& Right);

/** @brief Queries placement, mobile and host selection restrictions.
 * @param Installation Inventory record to consider.
 * @param Selection Original host filters before profile selection.
 * @param bAllowLocal Whether the game admits directly placed files.
 * @return True if this source and identity can be considered.
 */
bool CanSelect(const FModInstallation& Installation, const Loader::FPackageSelection& Selection, bool bAllowLocal);

/** @brief Chooses compatible revisions for one selection.
 * @param Installed Current inventory or projected inventory after removal.
 * @param Profile Preferences to apply.
 * @param Host Original host filters, requirements and pins.
 * @param OutPlan Replaced with the ordered plan or cleared on failure.
 * @validation Reads eligible manifests and delegates final validation to
 * ResolvePackageOrder. Version trials have a fixed work limit.
 * @return Success or a diagnostic identifying the failed selection.
 */
FModManagementResult Resolve(const TArray<FModInstallation>& Installed, const FModProfile& Profile,
                             const Loader::FPackageSelection& Host, FPlan& OutPlan);
} // namespace Mod::Management::Profiles
