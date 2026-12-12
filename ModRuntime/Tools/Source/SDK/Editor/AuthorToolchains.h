// Copyright (c) 2026 Nelaric Contributors
/** @file AuthorToolchains.h
 * @brief Stages discovered compilers into the author SDK plugin.
 * @details Part of ModTool's SDK generation and packaging.
 */
#pragma once

#include <filesystem>
#include <string_view>

namespace Mod::SDKTool
{
/// Layout required by the DevelopmentEditor binary in a new SDK.
inline constexpr std::string_view AuthorToolchainLayout = "compact-v1";

/// Older SDKs resolve compiler inputs in the original WASI directory tree.
inline constexpr std::string_view OriginalToolchainLayout = "wasi-sdk-33";

/** @brief Stages a relocatable wasm32 compiler and single-threaded C++
 * runtime.
 * @param ProjectDirectory Game project root for bundled archives.
 * @validation Verifies archive integrity through DiscoverAuthorToolchains.
 * Checks required programs, target libraries and headers before use.
 * @param Plugin Unpublished author SDK root owned by the caller.
 * @param Layout Toolchain layout understood by the packaged Editor.
 * @throws std::runtime_error For unsupported layouts or missing inputs.
 * @failure Discard the incomplete staging workspace.
 */
void StageAuthorToolchains(const std::filesystem::path& ProjectDirectory, const std::filesystem::path& Plugin,
                           std::string_view Layout);
} // namespace Mod::SDKTool
