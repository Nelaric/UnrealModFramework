// Copyright (c) 2026 Nelaric Contributors
/** @file NativeSDKWriter.h
 * @brief Writes native declarations into the author SDK.
 * @details Part of ModTool's SDK generation and packaging.
 */
#pragma once

#include "SDK/Packaging/SDKRequest.h"

namespace Mod::SDKTool
{
/** @brief Publishes C++ authoring headers, projected calls and the WASM type
 * registry.
 * @throws std::runtime_error if the contract cannot be encoded.
 * @param Request Inputs already selected for this operation.
 * @param Directory Directory used to resolve the paths for this operation.
 */
void WriteNativeSDK(const SDKRequest& Request, const fs::path& Directory);
/** @brief Contribute relocatable metadata for the bundled C++ toolchain
 * when its executor is registered.
 * @param Request Validated SDK inputs and active executor registrations.
 * @param Result Relocatable executor metadata being assembled.
 */
void DescribeNativeSDK(const SDKRequest& Request, Json& Result);
/** @brief Write and require the complete C++ include tree for that
 * toolchain.
 * @param Bundle SDK bundle root.
 * @param Request Validated SDK inputs and active executor registrations.
 */
void WriteNativeAuthoringFiles(const SDKRequest& Request, const fs::path& Bundle);
/** @brief Include compiler-specific input in the generated author plugin
 * only.
 * @param Data Author editor settings to populate.
 * @param Request Validated SDK inputs and active executor registrations.
 */
void WriteNativeSettings(const SDKRequest& Request, Json& Data);
} // namespace Mod::SDKTool
