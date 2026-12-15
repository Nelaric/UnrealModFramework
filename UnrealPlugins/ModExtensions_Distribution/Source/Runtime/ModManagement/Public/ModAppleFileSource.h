// Copyright (c) 2026 Nelaric Contributors
/** @file ModAppleFileSource.h
 * @brief Transfers a document picker's original file URL to a worker
 * without losing its sandbox grant.
 */
#pragma once

#include "Containers/UnrealString.h"

#if PLATFORM_MAC || PLATFORM_IOS
#include <CoreFoundation/CFURL.h>

/** @brief Objective-C++ entry points for NSOpenPanel and
 * UIDocumentPickerDelegate callbacks.
 */
namespace Mod::IO
{
/** @brief Retains the original selection and starts security-scoped access
 * in the picker callback.
 * @param FileURL Pass the original picker URL bridged to CFURLRef.
 * @return A process-local, single-use Source for CopyModSource, or empty
 * for a non-local selection.
 * @post CopyModSource consumes the reference even on failure. If the job is
 * discarded before CopyModSource runs, the owner must call
 * ReleasePickedModSource. Do not persist the reference.
 */
MODMANAGEMENT_API FString RetainPickedModSource(CFURLRef FileURL);

/** @brief Abandons an unused picker reference and balances any successful
 * access request.
 * @param Source Reference returned by RetainPickedModSource. Already
 * consumed references are ignored.
 */
MODMANAGEMENT_API void ReleasePickedModSource(const FString& Source);
} // namespace Mod::IO
#endif
