// Copyright (c) 2026 Nelaric Contributors
/** @file ModInstallation.h
 * @brief Exposes the process-wide inventory of inspected packages to
 * game-thread consumers.
 */
#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "Delegates/Delegate.h"
#include "Misc/Guid.h"
#include "Templates/Function.h"
#include "UObject/NameTypes.h"
#include "UObject/ObjectMacros.h"

#include "ModInstallation.generated.h"

/** @brief A snapshot of one package on disk, independent of its mount and
 * session state.
 * @details Changing this copy has no effect on the installation. Several
 * versions can share a GUID.
 */
USTRUCT(BlueprintType)
struct MODMANAGEMENT_API FModInstallation
{
	GENERATED_BODY()

	/** @brief Package identity. Only legacy packages placed directly in Mods may
	 * have an invalid GUID.
	 */
	UPROPERTY(BlueprintReadOnly, Category = "Mod")
	FGuid Guid;

	/// Display label from the archive, falling back to its loader identifier.
	UPROPERTY(BlueprintReadOnly, Category = "Mod")
	FString Name;

	/// Exact published version of this archive.
	UPROPERTY(BlueprintReadOnly, Category = "Mod")
	FString Version;

	/// Absolute path to the installed archive or the original file in Mods.
	UPROPERTY(BlueprintReadOnly, Category = "Mod")
	FString Path;

	/// Distribution provider instance, or None for a local package.
	UPROPERTY(BlueprintReadOnly, Category = "Mod")
	FName Provider;

	/// Provider-specific item reference, empty for a local package.
	UPROPERTY(BlueprintReadOnly, Category = "Mod")
	FString ItemId;

	/// True when the framework owns the installed copy and can remove it.
	UPROPERTY(BlueprintReadOnly, Category = "Mod")
	bool bManaged = false;

	/// True when the archive declares an external native extension.
	UPROPERTY(BlueprintReadOnly, Category = "Mod")
	bool bNative = false;

	/// Archive length in bytes.
	UPROPERTY(BlueprintReadOnly, Category = "Mod")
	int64 Size = 0;

	/** @brief Canonical loader key derived from Guid, or the original v5 key for
	 * a legacy package.
	 */
	UPROPERTY(BlueprintReadOnly, Category = "Mod")
	FString ModId;

	/** @brief Digest observed during inspection. It identifies the bytes of
	 * this snapshot and does not confer host approval.
	 */
	UPROPERTY(BlueprintReadOnly, Category = "Mod")
	FString ArchiveSha256;
};

/** @brief Process-wide installation operations. All entry points and
 * notifications run on the game thread.
 */
namespace Mod::Management
{
/** @brief Copies the current inventory, including unmounted and manually
 * placed packages.
 * @return A stable snapshot that callers may retain across change
 * notifications.
 */
MODMANAGEMENT_API TArray<FModInstallation> GetInstallations();

/** @brief Removes the exact managed version identified by Guid and Version.
 * @validation Refuses manual files, missing versions and versions still in
 * use.
 * @failure Returns false with a diagnostic in Error. The installation
 * remains in place.
 * @return True once the managed package is no longer installed.
 * @param Error Diagnostic populated when the operation fails.
 * @param Guid Persistent identity assigned by the Mod author.
 * @param Version Published release number.
 */
MODMANAGEMENT_API bool RemoveInstallation(const FGuid& Guid, const FString& Version, FString& Error);

/** @brief Gets the module-owned event emitted after a batch of inventory
 * changes.
 * @pre Release subscriptions before module shutdown.
 * @return A delegate whose listeners may query a fresh snapshot.
 */
MODMANAGEMENT_API FSimpleMulticastDelegate& OnInstallationsChanged();

/** @brief Installs a read-only download and records its provider instance
 * and item reference.
 * @pre Keep Path readable until Done runs. The caller owns and cleans up
 * the source.
 * @validation Checks download policy and provenance, then inspects a
 * private copy before commit.
 * @post Calls Done once with success, the installed record and an error
 * string. Rejection may be synchronous.
 * @failure Leaves existing archives untouched and returns an empty record
 * and a diagnostic.
 * @param Done Receives the install result and diagnostic.
 * @param ItemId Provider-local identifier of the remote listing.
 * @param Path Filesystem path of the requested file or directory.
 * @param Provider Configured distribution instance name.
 */
MODMANAGEMENT_API void InstallDownload(const FString& Path, FName Provider, const FString& ItemId,
                                       TFunction<void(bool, FModInstallation, FString)> Done);
} // namespace Mod::Management
