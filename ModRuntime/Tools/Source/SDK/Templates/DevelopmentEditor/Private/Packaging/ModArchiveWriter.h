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

/** @brief Private wire types shared by the cooker, native compiler and
 * archive writer.
 */
namespace Mod::Editor
{
/// Describes one cook platform and native library variant in a package.
struct FModCookTarget
{
	/// Target platform used to select compatible artifacts.
	const TCHAR* Platform;
	/// CPU architecture that the selected build targets.
	const TCHAR* Architecture;
	/** @brief Unreal cook flavor. Android ASTC and ETC2 share a platform and
	 * architecture.
	 */
	const TCHAR* CookPlatform;
	/// Library suffix, or nullptr for content-only platforms.
	const TCHAR* NativeSuffix;
};

/** @brief Returns all targets in wire order, independent of the current
 * author machine.
 * @return Immutable catalog backed by static storage.
 */
TConstArrayView<FModCookTarget> GetModCookTargets();

/** @brief Serializes a package object using compact JSON.
 * @param Object Object containing only JSON-compatible fields.
 * @return Serialized text without a byte order mark.
 */
FString PackageJson(const TSharedRef<FJsonObject>& Object);

/** @brief Owns one unfinished UMFMOD archive beside its destination.
 * @details Begin creates the temporary file, then AddTarget appends the
 * platform payloads. Commit validates the final matrix and index before
 * moving the completed archive to its destination. The destructor attempts
 * to remove an unpublished temporary file it owns.
 */
class FModArchiveWriter
{
public:
	/// Shared schema number for the manifest and the fixed-size header.
	static constexpr uint16 WireVersion = 6;

	/** @brief Prepares a writer for the selected subset of targets.
	 * @param OutputFile Final path. Commit will not replace an existing
	 * archive.
	 * @param TaskDirectory Private workspace whose name distinguishes partial
	 * archives.
	 * @param TargetCount Number of selected targets in catalog order.
	 */
	FModArchiveWriter(const FString& OutputFile, const FString& TaskDirectory, int32 TargetCount);
	/// Releases resources owned by the mod archive writer.
	~FModArchiveWriter();

	/** @brief Opens an exclusive partial archive and writes the manifest.
	 * @param Manifest Versioned package metadata prepared by the builder.
	 * @param OutError Reason for failure.
	 * @validation Checks the encoded size and creation of the output file.
	 * @return True when the archive can receive payloads.
	 */
	bool Begin(const TSharedRef<FJsonObject>& Manifest, FString& OutError);
	/** @brief Appends one target's containers followed by its optional native
	 * library.
	 * @pre Begin succeeded. Supply each selected target once in catalog order.
	 * @param Target Catalog entry for this release.
	 * @param Release Game release metadata for the target.
	 * @param Stage Staging directory, empty for native-only packages.
	 * @param PluginName GUID-derived name of the staged plugin.
	 * @param NativeLibrary Compiled library, empty for content-only packages.
	 * @param OutError Reason for failure.
	 * @validation Checks relative paths, container sets, payload bounds and
	 * native support.
	 * @failure Discard the writer. A partial payload may have been written.
	 * @return True when all files and the target index have been appended.
	 */
	bool AddTarget(const FModCookTarget& Target, const TSharedRef<FJsonObject>& Release, const FString& Stage,
	               const FString& PluginName, const FString& NativeLibrary, FString& OutError);
	/** @brief Writes the index and header and publishes the completed archive.
	 * @pre Begin and all AddTarget calls succeeded.
	 * @param Result Receives the artifact path and byte size on success.
	 * @param OutError Reason for failure.
	 * @validation Checks the selected target count and the final archive bounds.
	 * @return True when the file was published.
	 */
	bool Commit(TSharedRef<FJsonObject> Result, FString& OutError);

private:
	/// Records the destination selected for the mod archive writer.
	FString Destination;
	/// Records the partial selected for the mod archive writer.
	FString Partial;
	/// Number of targets selected for this build before cooking began.
	int32 ExpectedTargets;
	/// Owned writer released with the mod archive writer.
	TUniquePtr<FArchive> Writer;
	/// Shared groups state used by the mod archive writer.
	TArray<TSharedPtr<FJsonValue>> Groups;
	/// Records the manifest size selected for the mod archive writer.
	int64 ManifestSize = 0;
	/// Total number of payload entries across target groups.
	int32 EntryCount = 0;
	/// Only the writer that created the partial archive may remove it.
	bool bOwnsPartial = false;
};
} // namespace Mod::Editor
