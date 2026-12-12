// Copyright (c) 2026 Nelaric Contributors
/** @file ModFileCopy.h
 * @brief Shares the physical output and progress contract with
 * platform-specific readers.
 */
#pragma once

#include "Containers/UnrealString.h"
#include "Templates/Function.h"

/** @brief Internal synchronous import operations. All resources belong to
 * the current worker.
 */
namespace Mod::IO::Private
{
/** @brief Tracks one copy through source acquisition, transfer and possible
 * rollback.
 * @invariant Only successful exclusive creation transfers ownership of the
 * destination to this copy.
 */
struct FModFileCopy
{
	/// Maximum bytes per native read and per JNI buffer.
	static constexpr int32 BufferSize = 256 * 1024;
	/// Physical destination, resolved to its native path before creation.
	FString Destination;
	/// Borrowed for synchronous use on this worker only.
	TFunctionRef<bool(int64, int64)> Progress;
	/// Receives the first failure and any subsequent cleanup failure.
	FString& Error;
	/** @brief Whether rollback owns the partial file, including during a source
	 * close failure.
	 */
	bool bCreated = false;

	/** @brief Opens a local file read-only and copies its bytes through
	 * CopyStream.
	 * @validation Requires a regular file and obtains its size from the open
	 * handle.
	 * @param Path Filesystem path of the requested file or directory.
	 * @return True after copying the entire local archive.
	 */
	bool CopyPhysicalFile(const FString& Path);

	/** @brief Copies a reader into a new destination and closes the writer on
	 * every path.
	 * @param Total Expected bytes or -1 when unavailable.
	 * @param Read Fills at most the requested capacity. Returns the byte count,
	 * zero at EOF or -1 on error.
	 * @validation Checks the destination, declared and actual sizes, progress
	 * decisions and output errors.
	 * @failure Leaves deletion of a newly created file to CopyModSource after
	 * the reader closes.
	 * @return True after draining the input without error or cancellation.
	 */
	bool CopyStream(int64 Total, TFunctionRef<int32(uint8*, int32)> Read);

#if PLATFORM_ANDROID
	/** @brief Reads a content URI through the activity's ContentResolver under
	 * the app's URI grant.
	 * @pre Source has the content scheme and a nonempty authority.
	 * @failure Clears JNI exceptions and closes the provider stream before
	 * returning.
	 */
	bool CopyContentUri(const FString& Source);
#elif PLATFORM_MAC || PLATFORM_IOS
	/** @brief Distinguishes an in-memory picker reference from paths and
	 * user-supplied file URLs.
	 */
	static constexpr const TCHAR* PickerPrefix = TEXT("umf-picked-file:");

	/** @brief Consumes a picker reference or opens an ordinary local file URL.
	 * @param Source Original caller string, including the scheme.
	 * @param Path Validated local path for a file URL, empty for a picker
	 * reference.
	 * @failure Releases any acquired scope whether or not the copy succeeds.
	 */
	bool CopyAppleFile(const FString& Source, const FString& Path);
#endif
};
} // namespace Mod::IO::Private
