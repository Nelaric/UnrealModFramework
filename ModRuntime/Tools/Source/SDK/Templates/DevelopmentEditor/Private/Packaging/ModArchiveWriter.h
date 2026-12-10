// Copyright (c) 2026 Nelaric Contributors
/** @file ModArchiveWriter.h
 * @brief Writes the package archive for a cooked Mod.
 * @details Part of ModTool's author SDK templates.
 */
#pragma once

#include "CoreMinimal.h"

class FArchive;
class FJsonObject;
class FJsonValue;

namespace Mod::Editor
{
/// Describes one cook platform and native library variant in a package.
struct FModCookTarget
{
	/// Target platform used to select compatible artifacts.
	const TCHAR* Platform;
	/// CPU architecture that the selected build targets.
	const TCHAR* Architecture;
	/// Address of the cook platform accessed through the mod cook target.
	const TCHAR* CookPlatform;
	/// Address of the native suffix accessed through the mod cook target.
	const TCHAR* NativeSuffix;
};

/** @brief Borrows the static catalog of supported package targets.
 * @return Array view result for mod cook targets.
 */
TArrayView<const FModCookTarget> GetModCookTargets();

/** @brief Returns the package JSON associated with author SDK generation.
 * @param Object Object supplied for the current operation.
 * @return Text result for package JSON.
 */
FString PackageJson(const TSharedRef<FJsonObject>& Object);
/** @brief Handles package file digest for author SDK generation.
 * @param Filename Filename supplied for the current operation.
 * @return Text result for package file digest.
 */
FString PackageFileDigest(const FString& Filename);
/** @brief Records the package source for author SDK generation.
 * @param Filename Filename supplied for the current operation.
 * @param Relative Relative supplied for the current operation.
 * @param OutFiles Destination for the files.
 * @return True on success, or false when the operation cannot complete.
 */
bool RecordPackageSource(const FString& Filename, const FString& Relative, TArray<TSharedPtr<FJsonValue>>& OutFiles);
/** @brief Handles package source digest for author SDK generation.
 * @param Files Files supplied for the current operation.
 * @return Text result for package source digest.
 */
FString PackageSourceDigest(TArray<TSharedPtr<FJsonValue>>& Files);

/** @brief Owns one unfinished UMFMOD archive beside its destination.
 * @details Begin creates the temporary file, then AddTarget appends the
 * platform payloads. Commit validates the final matrix and index before
 * moving the completed archive to its destination. The destructor attempts
 * to remove an unpublished temporary file it owns.
 */
class FModArchiveWriter
{
public:
	/** @brief Initializes a mod archive writer for author SDK generation.
	 * @param OutputFile Destination for the output file.
	 * @param TaskDirectory Task directory supplied for the current operation.
	 */
	FModArchiveWriter(const FString& OutputFile, const FString& TaskDirectory);
	/// Releases resources owned by the mod archive writer.
	~FModArchiveWriter();

	/** @brief Opens the partial archive and writes the versioned manifest.
	 * @param Manifest Manifest supplied for the current operation.
	 * @param OutError Destination for the error.
	 * @return Whether the mod archive writer accepted the requested operation.
	 */
	bool Begin(const TSharedRef<FJsonObject>& Manifest, FString& OutError);
	/** @brief Appends one target's content containers and native library.
	 * @param Stage Empty for a target with no cooked content.
	 * @details Requires a successful Begin. Abandon the writer after failure.
	 * @param Target Target supplied for the current operation.
	 * @param Release Release supplied for the current operation.
	 * @param ProjectName Project name supplied for the current operation.
	 * @param NativeLibrary Native library supplied for the current operation.
	 * @param OutError Destination for the error.
	 * @return True on success, or false when the operation cannot complete.
	 */
	bool AddTarget(const FModCookTarget& Target, const TSharedRef<FJsonObject>& Release, const FString& Stage,
	               const FString& ProjectName, const FString& NativeLibrary, FString& OutError);
	/** @brief Finishes the archive and publishes the result at the requested path.
	 * @param Result Result record associated with the operation.
	 * @param OutError Destination for the error.
	 * @return Whether the mod archive writer accepted the requested operation.
	 */
	bool Commit(TSharedRef<FJsonObject> Result, FString& OutError);

private:
	/// Records the destination selected for the mod archive writer.
	FString Destination;
	/// Records the partial selected for the mod archive writer.
	FString Partial;
	/// Digest of the manifest input.
	FString ManifestDigest;
	/// Owned writer released with the mod archive writer.
	TUniquePtr<FArchive> Writer;
	/// Shared groups state used by the mod archive writer.
	TArray<TSharedPtr<FJsonValue>> Groups;
	/// Records the manifest size selected for the mod archive writer.
	int64 ManifestSize = 0;
	/// Number of entry entries tracked by the mod archive writer.
	int32 EntryCount = 0;
	/// Flag consulted when handling owns partial in the mod archive writer.
	bool bOwnsPartial = false;
};
} // namespace Mod::Editor
