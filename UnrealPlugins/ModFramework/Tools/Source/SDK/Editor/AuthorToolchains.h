// Copyright (c) 2026 Nelaric Contributors
/** @file AuthorToolchains.h
 * @brief Stages discovered compilers into the author SDK plugin.
 * @details Part of ModTool's SDK generation and packaging.
 */
#pragma once

#include "SDK/Packaging/SDKRequest.h"
#include <filesystem>

namespace Mod::SDKTool
{
/** @brief Stages the relocatable wasm32 compiler and its single-threaded C++
 * runtime.
 * @param Providers Enabled executor registrations in this release.
 * @param ProjectDirectory Game project directory used for relative SDK
 * locations.
 * @param Plugin Unpublished author SDK root, owned by the caller.
 * @throws std::runtime_error for missing headers, tools or libraries. The
 * caller discards the incomplete workspace on failure.
 */
void StageAuthorToolchains(const Json& Providers, const fs::path& ProjectDirectory, const fs::path& Plugin);
/// Install host-specific generated bindings and their compiler into a redistributable SDK.
void InstallAuthorToolchains(const Json& Manifest, const fs::path& ProjectDirectory, const fs::path& Bundle,
                             const fs::path& Author);
} // namespace Mod::SDKTool
