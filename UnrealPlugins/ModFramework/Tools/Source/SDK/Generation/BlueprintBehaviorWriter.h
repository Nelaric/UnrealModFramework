// Copyright (c) 2026 Nelaric Contributors
/** @file BlueprintBehaviorWriter.h
 * @brief Generates Blueprint behavior support for the author SDK.
 * @details Part of ModTool's SDK generation and packaging.
 */
#pragma once

#include "SDK/Manifest/JsonDocument.h"

#include <filesystem>
#include <string>

namespace Mod::SDKTool
{
/** @brief Writes reflected behavior types and the GameExportBlueprintSDK
 * catalog.
 * @param Contract Borrowed, resolved SDK view with stable type and
 * operation identities.
 * @param Plugin Published plugin name used for headers and outcome types.
 * @param APIMacro Export macro of the generated GameExport module.
 * @param Module Module root receiving the Public and Private sources.
 * @param bGameHost Only host output registers the catalog and calls ModEnv.
 * @throws std::runtime_error For conflicting identities, invalid
 * inheritance or unsupported projections.
 */
void WriteBlueprintBehaviors(const Json& Contract, const std::string& Plugin, const std::string& APIMacro,
                             const std::filesystem::path& Module, bool bGameHost);
} // namespace Mod::SDKTool
