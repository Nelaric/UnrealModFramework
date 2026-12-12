// Copyright (c) 2026 Nelaric Contributors
/** @file AuthorToolchains.h
 * @brief Stages discovered compilers into the author SDK plugin.
 * @details Part of ModTool's SDK generation and packaging.
 */
#pragma once

#include <filesystem>

namespace Mod::SDKTool
{
/** @brief Stages a relocatable wasm32 compiler and single-threaded C++
 * runtime.
 * @param ProjectDirectory Game project root for bundled archives.
 * @validation Verifies archive integrity through DiscoverAuthorToolchains.
 * Checks required programs, target libraries and headers before use.
 * @param Plugin Unpublished author SDK root owned by the caller.
 * @throws std::runtime_error For missing headers, tools or libraries.
 * @failure Discard the incomplete staging workspace.
 */
void StageAuthorToolchains(const std::filesystem::path& ProjectDirectory, const std::filesystem::path& Plugin);
} // namespace Mod::SDKTool
