// Copyright (c) 2026 Nelaric Contributors
/** @file NativeSDKWriter.h
 * @brief Writes native declarations into the author SDK.
 * @details Part of ModTool's SDK generation and packaging.
 */
#pragma once

#include "SDK/Packaging/SDKRequest.h"

namespace Mod::SDKTool
{
/** @brief Publishes C++ headers, projected calls and the WASM type registry.
 * @param Request Resolved author SDK inputs and export contract.
 * @param Directory Output directory for the native author SDK.
 * @throws std::runtime_error If the contract cannot be encoded.
 */
void WriteNativeSDK(const SDKRequest& Request, const fs::path& Directory);
} // namespace Mod::SDKTool
