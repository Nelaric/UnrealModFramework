// Copyright (c) 2026 Nelaric Contributors
/** @file DirectoryReplacement.h
 * @brief Manages staged replacement of a published directory.
 * @details Part of ModTool's platform adapters.
 */
#pragma once

#include <filesystem>

namespace Mod::Platform
{
/** @brief Publishes a staged directory over an existing directory.
 * @pre Hold the destination's publication lock and stage on its filesystem.
 * @param Incoming Directory containing the complete next version.
 * @param Destination Currently published directory.
 * @details On POSIX the old directory moves to Incoming. On Windows it
 * moves to Previous beside Incoming. The caller owns backup cleanup.
 * @throws std::filesystem_error when the replacement cannot be committed.
 */
void ReplaceDirectory(const std::filesystem::path& Incoming, const std::filesystem::path& Destination);
} // namespace Mod::Platform
