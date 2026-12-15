// Copyright (c) 2026 Nelaric Contributors
/** @file ModFileSource.h
 * @brief Physical storage and streaming imports for the runtime HAL.
 */
#pragma once

#include "Containers/UnrealString.h"
#include "Templates/Function.h"

/// Local file services for installing Mod packages.
namespace Mod::IO
{
/** @brief Returns the absolute per-game ModStorage path in persistent user
 * storage.
 * @post The directory need not exist yet.
 */
MODMANAGEMENT_API FString ModStorageDirectory();

/** @brief Copies one local source into a new physical file on the calling
 * worker thread.
 * @param Source Physical path, local file URL, Android content URI with an
 * active read grant, or a single-use Apple picker reference from
 * RetainPickedModSource.
 * @param Destination Fresh local .partial path reserved by the caller for
 * this operation.
 * @param Progress Called synchronously with bytes copied and total bytes
 * (-1 if unknown). Return false to cancel, including on the initial call
 * with zero bytes copied.
 * @param Error Receives a diagnostic on failure and is empty on success.
 * @pre Keep the source grant valid and the destination path under exclusive
 * control until return.
 * @validation Rejects remote addresses, existing destinations and transfers
 * over 64 GiB.
 * @return True after the complete stream has been written, flushed and
 * closed.
 * @failure On error or cancellation, closes the streams and removes only
 * the file it created. A cleanup failure is included in Error. The source
 * is never removed.
 */
MODMANAGEMENT_API bool CopyModSource(const FString& Source, const FString& Destination,
                                     TFunctionRef<bool(int64, int64)> Progress, FString& Error);
} // namespace Mod::IO
