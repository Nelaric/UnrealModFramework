// Copyright (c) 2026 Nelaric Contributors
/** @file NexusPackage.h
 * @brief Streams one UMF package through Nexus' ZIP transport without
 * mounting or executing it.
 */
#pragma once

#include "Serialization/Archive.h"
#include "Templates/SharedPointer.h"

namespace Mod::Distribution::Nexus
{
/** @brief Receives HTTP bytes on the transport thread and owns a new file
 * until commit.
 * @invariant The destination always comes from the request. No archive
 * member can select a path.
 */
class FPackageSink : public FArchive
{
public:
	/** @brief Opens an exclusive destination for a raw package or single-package
	 * ZIP response.
	 * @pre Path is an absolute caller-owned temporary path. ExpectedBytes is
	 * zero when unknown.
	 * @failure Returns null if the destination cannot be created without
	 * replacing an existing file.
	 * @param ExpectedBytes Advertised transfer size in bytes.
	 * @param Path Filesystem path of the requested file or directory.
	 * @return New stream handle or null on failure.
	 */
	static TSharedPtr<FPackageSink> Open(const FString& Path, int64 ExpectedBytes);

	/** @brief Validates the final byte count, package framing and file close.
	 * @pre Transport has stopped writing.
	 * @return The extracted byte length on success, zero on failure.
	 * @param ContentLength Declared message body length in bytes.
	 */
	virtual int64 Commit(int64 ContentLength) = 0;

	/** @brief Closes the writer and removes only the uncommitted destination
	 * created by Open.
	 * @pre The request has completed or was cancelled. Safe to call more than
	 * once.
	 */
	virtual void Discard() = 0;
};

/** @brief Sequential source for an uncompressed single-member ZIP, including
 * its transport metadata.
 */
class FPackageSource
{
public:
	/** @brief Opens a physical UMF package for a read-only upload. Returns null
	 * for an invalid source.
	 * @param Path Filesystem path of the requested file or directory.
	 * @return New stream handle or null on failure.
	 */
	static TSharedPtr<FPackageSource> Open(const FString& Path);

	/// Releases the input file without changing the source.
	virtual ~FPackageSource() = default;

	/// Returns the exact size in bytes of the ZIP body sent to Nexus.
	virtual int64 Size() const = 0;

	/** @brief Emits up to Limit bytes, advancing the input once. A failed read
	 * invalidates the session.
	 * @pre The server part size has been checked to fit a positive int32.
	 * @param Limit Maximum number of bytes to read.
	 * @param Out Destination for the decoded value or transferred bytes.
	 * @return True when the requested part was read.
	 */
	virtual bool ReadPart(int32 Limit, TArray<uint8>& Out) = 0;
};
} // namespace Mod::Distribution::Nexus
