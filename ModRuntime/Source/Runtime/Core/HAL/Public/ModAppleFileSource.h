// Copyright (c) 2026 Nelaric Contributors
/** @file ModAppleFileSource.h
 * @brief Transfers a document picker's original file URL to a worker without losing its sandbox grant.
 */
#pragma once

#include "Containers/UnrealString.h"

#if PLATFORM_MAC || PLATFORM_IOS
#if defined(__OBJC__)
@class NSURL;
#endif

/// Objective-C++ entry points for NSOpenPanel and UIDocumentPickerDelegate callbacks.
namespace Mod::IO
{
#if defined(__OBJC__)
/** @brief Retains the original selection and starts security-scoped access in the picker callback.
 * @param FileURL The actual file URL supplied by the system, before conversion to a string.
 * @return A process-local, single-use Source for CopyModSource, or empty for a non-local selection.
 * @post CopyModSource consumes the reference even on failure. If the job is discarded before
 * CopyModSource runs, the owner must call ReleasePickedModSource. Do not persist the reference.
 */
HAL_API FString RetainPickedModSource(NSURL* FileURL);
#endif

/** @brief Abandons an unused picker reference and balances any successful access request.
 * @param Source Reference returned by RetainPickedModSource. Already consumed references are ignored.
 */
HAL_API void ReleasePickedModSource(const FString& Source);
} // namespace Mod::IO
#endif
