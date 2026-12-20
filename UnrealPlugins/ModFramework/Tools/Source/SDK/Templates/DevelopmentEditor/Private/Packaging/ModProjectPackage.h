// Copyright (c) 2026 Nelaric Contributors
/** @file ModProjectPackage.h
 * @brief Resolves package inputs for a development Mod project.
 * @details Part of ModTool's author SDK templates.
 */
#pragma once

#include "CoreMinimal.h"

/// Preparation shared by interactive and unattended author builds.
namespace Mod::Editor
{
/** @brief Persistent identity and asset mapping for one build.
 */
struct FProjectModStage
{
	/// Persistent identity read from the author project's DefaultGame.ini.
	FGuid Guid;
	/// Temporary plugin name derived from the canonical GUID.
	FString PluginName;
	/// Staged asset directory, empty for a program-only package.
	FString ContentDirectory;
	/** @brief Original package names mapped to saved package names under the
	 * temporary mount.
	 */
	TMap<FName, FString> MigratedPackages;
	/// Source sequences in dependency order for portable capture.
	TArray<FName> AnimationSources;

	/** @brief Rewrites an author object path using the actual migration result.
	 * @pre StageProjectContent succeeded.
	 * @param Path Source object path, replaced by the packaged path on success.
	 * @validation Requires a saved project asset, a valid top-level path and
	 * the wire length limit.
	 * @return False without changing Path when the object cannot be mapped.
	 */
	bool RemapObjectPath(FString& Path) const;
};

/** @brief Resolve the persistent Mod GUID before extracting public service
 * declarations.
 * @param OutGuid Project identity, created once under a cross-process
 * lock.
 * @param OutError Receives the failure reason.
 * @return False if the project configuration is unavailable or invalid.
 */
bool ResolveProjectGuid(FGuid& OutGuid, FString& OutError);

/** @brief Parses a project or extension GUID.
 * @param Text Authored GUID, with or without standard hyphens.
 * @param OutGuid Parsed value on success.
 * @validation Rejects zero and all other GUID formats.
 * @return Whether the value identifies a Mod.
 */
bool ParseModGuid(const FString& Text, FGuid& OutGuid);

/** @brief Waits for a child packaging process and forwards its log output.
 * @param Deadline Absolute FPlatformTime::Seconds value, shared by stages.
 * @return True on a zero exit before cancellation. Expiry requests
 * termination of the child process tree.
 * @param Executable Executable supplied for the current operation.
 * @param Arguments Arguments supplied to the selected tool or process.
 * @param WorkingDirectory Directory from which relative process paths are
 * resolved.
 */
bool RunPackagingProcess(const FString& Executable, const FString& Arguments, double Deadline,
                         const FString& WorkingDirectory = {});
/** @brief Determine whether packaging requires an asset cook.
 * @return Whether the project contains saved assets that would be migrated
 * for cooking.
 */
bool HasModProjectContent();

/** @brief Resolves the persistent Mod identity and stages saved assets under
 * its plugin mount.
 * @param WorkDirectory Private task directory.
 * @param bHasPrograms True when an empty content set is allowed.
 * @param bPortable Collect the complete source for all platforms.
 * @param OutStage Identity and migrated package names on success.
 * @param OutError Reason for failure.
 * @validation Checks for package inputs, a unique valid project GUID and
 * successful asset migration.
 * @sideeffects Persists a missing GUID once. It survives failed cooks and
 * retries.
 * @failure The caller owns any partial files in WorkDirectory. Discard
 * OutStage.
 * @return Whether the selected inputs are ready for packaging.
 */
bool StageProjectContent(const FString& WorkDirectory, bool bHasPrograms, bool bPortable, FProjectModStage& OutStage,
                         FString& OutError);
} // namespace Mod::Editor
