// Copyright (c) 2026 Nelaric Contributors
/** @file ModArchiveWriter.h
 * @brief Writes the UMFMOD envelope in the author DevelopmentEditor.
 * @details Standalone programs retain v7. Packages with assets contain
 * both portable sections in v8, with optional WASM in the same archive.
 */
#pragma once

#include "CoreMinimal.h"

class FArchive;
class FJsonObject;
class FJsonValue;

namespace ModContent
{
struct FPortablePayload;
}

/// Author-side inventory and atomic publication of UMFMOD packages.
namespace Mod::Editor
{
/** @brief Encodes an archive metadata object as compact JSON.
 * @param Object Source metadata, consumed synchronously.
 * @return Encoded text or an empty string on serialization failure.
 */
FString PackageJson(const TSharedRef<FJsonObject>& Object);

/** @brief Records a source file in the Mod source inventory.
 * @param Filename Stable snapshot in the staging directory.
 * @param Relative Path used for identity, independent of the host.
 * @param OutFiles Inventory appended to only on success.
 * @return False on read failure, digest error or excessive count.
 */
bool RecordPackageSource(const FString& Filename, const FString& Relative, TArray<TSharedPtr<FJsonValue>>& OutFiles);

/** @brief Records a frozen source section in the Mod source inventory.
 * @param Bytes Complete source section, borrowed for the call.
 * @param Relative Logical path of this section in the archive.
 * @param OutFiles Inventory appended to only on success.
 * @return False for invalid size, digest error or excessive count.
 */
bool RecordPackageSource(TConstArrayView<uint8> Bytes, const FString& Relative,
                         TArray<TSharedPtr<FJsonValue>>& OutFiles);

/** @brief Hashes a source inventory in path order.
 * @param Files Records from RecordPackageSource. Sorted in place.
 * @return Lowercase SHA-256 or an empty string on failure.
 */
FString PackageSourceDigest(TArray<TSharedPtr<FJsonValue>>& Files);

/** @brief Owns one unfinished archive beside its destination.
 * @details Call Begin, then AddPortableContent if declared, then Commit.
 * A single thread owns the writer. Abandon it after any failed operation.
 */
class FModArchiveWriter
{
public:
	/** @brief Chooses a temporary path without creating the file.
	 * @param OutputFile New .mod file path.
	 * @param TaskDirectory Unique directory for this author request.
	 */
	FModArchiveWriter(const FString& OutputFile, const FString& TaskDirectory);
	/// Closes the writer and removes its unpublished partial file.
	~FModArchiveWriter();

	/** @brief Opens the partial archive and writes the versioned manifest.
	 * @param Manifest Owned by the builder and consumed synchronously.
	 * @param WasmFile Standard WASM binary or empty for assets alone.
	 * @param OutError Failure explanation.
	 * @validation Checks the game, payload declarations and WASM framing.
	 * @return Whether the manifest and optional program were written.
	 */
	bool Begin(const TSharedRef<FJsonObject>& Manifest, const FString& WasmFile, FString& OutError);

	/** @brief Appends both compiler outputs in canonical L0 then L1 order.
	 * @param Payload Encoded content, borrowed only for this call.
	 * @param OutError Failure explanation.
	 * @pre Begin succeeded with a portable declaration.
	 * @validation Requires the declared contract and bounded sections.
	 * @return Whether both sections were hashed and written.
	 */
	bool AddPortableContent(const ModContent::FPortablePayload& Payload, FString& OutError);

	/** @brief Publishes the archive without replacing a destination file.
	 * @param Result Receives path, digest and byte count on success.
	 * @param OutError Failure explanation.
	 * @validation Checks presence of all declared payloads and size limits.
	 * @return True after closing, hashing and moving the complete archive.
	 */
	bool Commit(TSharedRef<FJsonObject> Result, FString& OutError);

private:
	/// Final .mod file path.
	FString Destination;
	/// Path of the exclusively created staging file.
	FString Partial;
	/// Lowercase SHA-256 over the exact serialized manifest bytes.
	FString ManifestDigest;
	/// Owned file writer until closure or destruction.
	TUniquePtr<FArchive> Writer;
	/// Descriptor for the optional program preceding content bytes.
	TSharedPtr<FJsonObject> WasmEntry;
	/// Declared host contract digest, empty for standalone WASM.
	FString ContractDigest;
	/// Descriptors for the two sections, populated together.
	TArray<TSharedPtr<FJsonValue>> ContentEntries;
	/// Length in bytes of the manifest following the fixed header.
	int64 ManifestSize = 0;
	/// True after exclusive creation and before publication.
	bool bOwnsPartial = false;
};
} // namespace Mod::Editor
