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
/** @brief Writes reflected behavior types for both host and authoring SDKs.
 * @param Contract Contract supplied for the current operation.
 * @param Plugin Plugin supplied for the current operation.
 * @param APIMacro API macro supplied for the current operation.
 * @param Module Module whose inputs or declarations are being processed.
 * @param bGameHost Whether to apply the game host behavior.
 */
void WriteBlueprintBehaviors(const Json& Contract, const std::string& Plugin, const std::string& APIMacro,
                             const std::filesystem::path& Module, bool bGameHost);
} // namespace Mod::SDKTool
