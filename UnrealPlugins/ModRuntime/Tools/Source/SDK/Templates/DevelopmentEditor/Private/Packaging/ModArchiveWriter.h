// Copyright (c) 2026 Nelaric Contributors
/** @file ModArchiveWriter.h
 * @brief Writes a portable program, one cooked payload, or both into a Mod
 * archive.
 * @details Part of ModTool's author SDK templates.
 */
#pragma once

#include "CoreMinimal.h"

class FArchive;
class FJsonObject;
class FJsonValue;

namespace Mod::Editor
{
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
 * @details Begin writes the manifest and optional program. AddContent appends
 * the single declared cook. Commit validates the payload index before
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
	 * @param Manifest Owned by the builder. Consumed synchronously.
	 * @param WasmFile One compiler output path, empty when there are no Wasm
	 * classes.
	 * @failure Abandon this writer. Its destructor removes only its own
	 * unpublished partial file.
	 * @param OutError Destination for the error.
	 * @return Whether the mod archive writer accepted the requested operation.
	 */
	bool Begin(const TSharedRef<FJsonObject>& Manifest, const FString& WasmFile, FString& OutError);
	/** @brief Appends the containers from the declared cook once.
	 * @param Stage Root of the isolated UE staging directory.
	 * @param ProjectName Display name of the author project.
	 * @param PluginName GUID-derived staged plugin mount.
	 * @param OutError Failure explanation.
	 * @pre Begin succeeded and the manifest declares a target.
	 * @return False on a missing or invalid container set. Abandon the writer
	 * on failure.
	 */
	bool AddContent(const FString& Stage, const FString& ProjectName, const FString& PluginName, FString& OutError);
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
	/// Descriptor of the program written before the cooked containers.
	TSharedPtr<FJsonObject> WasmEntry;
	/** @brief Empty for a portable program. Otherwise identifies the declared
	 * container format.
	 */
	FString Backend;
	/// Flat container index, populated once after a successful cook.
	TArray<TSharedPtr<FJsonValue>> ContentEntries;
	/// Records the manifest size selected for the mod archive writer.
	int64 ManifestSize = 0;
	/// Number of payloads including the optional program.
	int32 EntryCount = 0;
	/// Flag consulted when handling owns partial in the mod archive writer.
	bool bOwnsPartial = false;
};
} // namespace Mod::Editor
