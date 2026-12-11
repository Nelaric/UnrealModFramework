// Copyright (c) 2026 Nelaric Contributors
/** @file NativeSDKWriter.h
 * @brief Writes native declarations into the author SDK.
 * @details Part of ModTool's SDK generation and packaging.
 */
#pragma once

#include "SDK/Packaging/SDKRequest.h"

namespace Mod::SDKTool
{
/** @brief Publishes standalone C++ authoring headers and the existing C ABI
 * client.
 * @param Request Inputs already selected for this operation.
 * @param Directory Directory used to resolve the paths for this operation.
 */
void WriteNativeSDK(const SDKRequest& Request, const fs::path& Directory);
} // namespace Mod::SDKTool
