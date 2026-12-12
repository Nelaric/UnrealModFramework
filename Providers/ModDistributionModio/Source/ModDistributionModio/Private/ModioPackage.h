// Copyright (c) 2026 Nelaric Contributors
/** @file ModioPackage.h
 * @brief Single-package ZIP transport for mod.io. The caller owns all local
 * paths.
 */
#pragma once

#include "CoreMinimal.h"
#include "Serialization/Archive.h"
#include "Templates/Atomic.h"

/** @brief Private ZIP transport. Stored uploads and stored or deflated
 * downloads carry a single .mod.
 */
namespace Mod::Distribution::Modio
{
/** @brief The service requires each non-final multipart PUT to contain
 * exactly 50 MiB.
 */
inline constexpr int32 PartBytes = 50 * 1024 * 1024;

/** @brief Owns one source handle. A single worker prepares and reads it,
 * with cancellation from the game thread.
 */
class FPackageUpload
{
public:
	/** @brief Opens a caller-supplied package and computes the ZIP header and
	 * directory.
	 * @pre Path is absolute. Call once on a worker before ReadPart.
	 * @failure Returns false on cancellation, read failure or a size outside
	 * the service limit.
	 * @param Path Filesystem path of the requested file or directory.
	 * @return True if the archive is ready for upload.
	 */
	bool Prepare(const FString& Path);

	/** @brief Reads up to one part of the virtual ZIP into Out.
	 * @pre Prepare succeeded. Only one read may be active.
	 * @validation Rejects out-of-range offsets and detects short source reads.
	 * @failure Discard Out on failure.
	 * @param Offset Byte offset into the upload stream.
	 * @param Out Destination for the decoded value or transferred bytes.
	 * @return True when the requested part was read.
	 */
	bool ReadPart(int64 Offset, TArray<uint8>& Out);

	/// Returns the total ZIP wire size in bytes after successful preparation.
	int64 Size() const;

	/// Signals the worker to stop at the next read boundary.
	void Cancel();

private:
	/// Kept open from ZIP preparation through the last part.
	TUniquePtr<FArchive> Input;
	/// Local file header with a known size and the ZIP-required CRC.
	TArray<uint8> Header;
	/// Central directory and end records, including ZIP64 when needed.
	TArray<uint8> Footer;
	/// Set on terminal delivery, read by the worker.
	TAtomic<bool> bCancelled{false};
};

/** @brief A bounded HTTP response sink. Only a successful Commit transfers
 * ownership of the file to the caller.
 */
class FPackageDownload final : public FArchive
{
public:
	/** @brief Records the absolute staging path and size from the fresh file
	 * record. Defers opening until the ZIP header.
	 * @param ExpectedBytes Advertised transfer size in bytes.
	 * @param Path Filesystem path of the requested file or directory.
	 */
	FPackageDownload(FString Path, int64 ExpectedBytes);

	/** @brief Discards any uncommitted file once the last HTTP reference
	 * releases the stream.
	 */
	virtual ~FPackageDownload() override;

	/** @brief Consumes an HTTP chunk on the transport thread.
	 * @validation Parses ZIP sizes, checks expansion bounds and ignores archive
	 * paths for all local writes.
	 * @failure Sets the archive error flag to stop the request.
	 * @param Data Bytes available for this transfer.
	 * @param Length Number of bytes in this chunk.
	 */
	virtual void Serialize(void* Data, int64 Length) override;

	/** @brief After HTTP success, closes and verifies the single entry. Removes
	 * any incomplete output on failure.
	 * @return True if the complete payload was published to disk.
	 */
	bool Commit();

	/** @brief Stops further writes and removes only a staging file opened by
	 * this stream. Safe during cancellation.
	 */
	void Discard();

private:
	/// Owns the decoder and sole output handle, accessed under Mutex.
	struct FEntry;
	/// Serializes game-thread cancellation with HTTP writes.
	FCriticalSection Mutex;
	/** @brief Null after Commit or Discard. A late HTTP write cannot reopen the
	 * destination.
	 */
	TUniquePtr<FEntry> Entry;
};
} // namespace Mod::Distribution::Modio
