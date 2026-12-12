// Copyright (c) 2026 Nelaric Contributors
/** @file GameModConfig.h
 * @brief Project SDK settings shared by the standalone host tools.
 */
#pragma once

#include <filesystem>
#include <nlohmann/json.hpp>

/// Build-time settings for the same project across all host targets.
namespace Mod::Tools::GameModConfig
{
/** @brief Locates the project's Mod configuration independently of the working directory.
 * @param Project The game's .uproject descriptor.
 * @return The project-level DefaultGameMod.ini path, which need not exist.
 */
std::filesystem::path FileFor(const std::filesystem::path& Project);

/** @brief Reads only the explicit [ModSDK] keys for tool requests.
 * @param File Project configuration path returned by FileFor.
 * @return The supplied SDK fields, or an empty object when absent. Callers
 * apply publication and target-specific defaults.
 * @throws std::runtime_error for unreadable files or unsupported SDK entries.
 */
nlohmann::json ReadSDK(const std::filesystem::path& File);
} // namespace Mod::Tools::GameModConfig
