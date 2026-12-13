// Copyright (c) 2026 Nelaric Contributors
/** @file AuthorToolchains.h
 * @brief Stages discovered compilers into the author SDK plugin.
 * @details Part of ModTool's SDK generation and packaging.
 */
#pragma once

#include <filesystem>

namespace Mod::SDKTool
{
/** @brief Stages the relocatable wasm32 compiler and its single-threaded C++
 * runtime.
 * @param ProjectDirectory Game project directory used for relative SDK
 * locations.
 * @param Plugin Unpublished author SDK root, owned by the caller.
 * @throws std::runtime_error for missing headers, tools or libraries. The
 * caller discards the incomplete workspace on failure.
 */
void StageAuthorToolchains(const std::filesystem::path& ProjectDirectory, const std::filesystem::path& Plugin);
} // namespace Mod::SDKTool
