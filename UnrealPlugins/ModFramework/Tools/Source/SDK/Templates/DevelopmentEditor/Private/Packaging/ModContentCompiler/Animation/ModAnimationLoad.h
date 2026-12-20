// Copyright (c) 2026 Nelaric Contributors
/** @file ModAnimationLoad.h
 * @brief Prepares migrated sequences for editor preview compression.
 */
#pragma once

#include "CoreMinimal.h"

class FLinkerInstancingContext;
namespace UE::AssetTools
{
struct FPackageMigrationContext;
}

/// Author commandlet operations on isolated copies of Mod assets.
namespace Mod::Editor
{
struct FProjectModStage;

/** @brief Uses the source clock for editor previews while loading
 * animations.
 * @details UE can request compression during PostLoad, before the portable
 * serializer gets to select the actual target rates.
 */
class FAnimationSourceLoad
{
public:
	/// Starts an empty load scope.
	FAnimationSourceLoad();
	/// Restores temporary properties and releases the loaded assets.
	~FAnimationSourceLoad();
	/// The scope uniquely owns the temporarily installed rate values.
	FAnimationSourceLoad(const FAnimationSourceLoad&) = delete;
	/** @brief Prevents replacement of an active load scope.
	 * @return Assignment is deleted.
	 */
	FAnimationSourceLoad& operator=(const FAnimationSourceLoad&) = delete;

	/** @brief Handles the phases before loading and saving source copies.
	 * @param Context Current AssetTools migration.
	 * @param Stage Package identities collected from the project registry.
	 * @param Error First failure to prepare an animation source.
	 * @pre Only used for migration under this Mod's temporary mount.
	 */
	void OnMigration(UE::AssetTools::FPackageMigrationContext& Context, const FProjectModStage& Stage, FString& Error);

	/** @brief Reopens migrated sequences for portable compilation.
	 * @param Stage Completed mapping to the mounted source directory.
	 * @param Error First load failure.
	 * @return True if all animation packages are ready for capture.
	 */
	bool Open(const FProjectModStage& Stage, FString& Error);

private:
	struct FEntry;

	/** @brief Loads a package before the editor evaluates its target rates.
	 * @param Source Package to read from disk.
	 * @param Destination Name under the isolated Mod namespace.
	 * @param Instancing Asset remapping while migrating, otherwise null.
	 * @param Error Diagnostic if loading fails.
	 * @return True when the package has been loaded successfully.
	 */
	bool Load(FName Source, const FString& Destination, const FLinkerInstancingContext* Instancing, FString& Error);

	/** @brief Holds the source clock until the package finishes loading.
	 * @param Package Package with its exports already deserialized.
	 * @param Error Diagnostic if a sequence has no usable data model.
	 * @return True if every sequence is ready for editor initialization.
	 */
	bool Protect(UPackage& Package, FString& Error);

	/// Restores authored rates before source save or portable capture.
	void RestoreRates();

	/// Sequences with a temporary preview clock during this load.
	TArray<TUniquePtr<FEntry>> Entries;
};
} // namespace Mod::Editor
