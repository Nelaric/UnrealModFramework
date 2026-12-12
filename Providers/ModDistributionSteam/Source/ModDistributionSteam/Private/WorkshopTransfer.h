// Copyright (c) 2026 Nelaric Contributors
/** @file WorkshopTransfer.h
 * @brief Private archive I/O for the ModDistributionSteam module.
 * @details Only a single physical archive crosses the Workshop boundary.
 */
#pragma once

#include "Async/Future.h"
#include "Containers/UnrealString.h"

#include <atomic>

/// Private implementation of the Steam Workshop distribution provider.
namespace Mod::Distribution::Steam
{
/** @brief Owns one worker and its exclusively created output.
 * @pre Start one transfer on the game thread and keep the object stationary.
 * @details The worker only accesses its paths, byte counters and stop flag.
 * The game thread retains the upload directory through Steam submission.
 */
class FWorkshopTransfer final
{
public:
	/// Stops and joins any worker, then removes unclaimed output and staging.
	~FWorkshopTransfer();

	/** @brief Stages just the specified file for SetItemContent.
	 * @param Source Absolute archive path supplied by the caller.
	 * @pre The caller owns the path and keeps the file stable until copied.
	 * @failure Reports directory or copy errors through Succeeded.
	 */
	void StageUpload(const FString& Source);

	/** @brief Copies the provider's archive out of a ready installation.
	 * @param Folder Absolute installation directory returned by Steam.
	 * @param Target Absolute path supplied by the caller.
	 * @pre Steam has finished downloading and the item uses folder content.
	 * @failure Rejects links, missing archives and existing targets.
	 */
	void CopyDownload(const FString& Folder, const FString& Target);

	/// Requests a stop between blocks. The worker still owns its handles.
	void Cancel();

	/** @brief Tests completion without waiting.
	 * @return True once the worker has released all handles.
	 */
	bool IsReady() const;

	/** @brief Reads the worker outcome on the game thread.
	 * @pre IsReady returned true.
	 * @return True only after copying and closing the entire archive.
	 */
	bool Succeeded() const;

	/** @brief Transfers ownership of a downloaded file to the caller.
	 * @pre A successful download has passed final target validation.
	 * @post Destruction leaves the destination in place.
	 */
	void KeepDownload();

	/** @brief Provides the isolated directory for Steam submission.
	 * @pre StageUpload succeeded.
	 * @return Absolute path valid through the transfer's lifetime.
	 */
	const FString& GetUploadFolder() const;

	/** @brief Samples the worker's progress for game-thread delivery.
	 * @return Number of bytes successfully written.
	 */
	int64 GetCopied() const;

	/** @brief Reads the physical archive length.
	 * @return Number of bytes in the source, or zero before opening.
	 */
	int64 GetSize() const;

private:
	/** @brief Streams a physical file into a new exclusive destination.
	 * @param Source Nonempty absolute file path.
	 * @pre The destination path is set before launching the worker.
	 * @return False on cancellation or I/O failure.
	 */
	bool Copy(const FString& Source);

	/// Exclusive upload directory, empty for downloads.
	FString UploadFolder;

	/// Never taken from user-editable Workshop metadata.
	FString Destination;

	/// Set only after exclusive creation. Read after joining the worker.
	bool bOwnsFile = false;

	/// Cross-thread cancellation, checked before each block.
	std::atomic<bool> bStop{false};

	/// Bytes copied so far.
	std::atomic<int64> Copied{0};

	/// Source length in bytes, published once the file is open.
	std::atomic<int64> Size{0};

	/// Completion synchronizes ownership with the game thread.
	TFuture<bool> Worker;
};
} // namespace Mod::Distribution::Steam
