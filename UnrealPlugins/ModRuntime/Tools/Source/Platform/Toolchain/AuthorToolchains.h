// Copyright (c) 2026 Nelaric Contributors
/** @file AuthorToolchains.h
 * @brief Discovers host compiler roots for author SDK staging.
 * @details Part of ModTool's platform adapters.
 */
#pragma once

#include <filesystem>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace Mod::Platform
{
/// Publisher context used to resolve a relative WASI_SDK_PATH.
struct AuthorToolchainRequest
{
	/// Absolute path to the game project directory.
	std::filesystem::path WorkingDirectory;
};

/// A toolchain name and the directory staged into the author SDK.
struct AuthorToolchain
{
	/// Name by which this record is identified in the native host tools.
	std::string Name;
	/// Filesystem location for root used by the author toolchain.
	std::filesystem::path Root;
};

/// Callback type used for author toolchain progress in the native host tools.
using AuthorToolchainProgress = std::function<void(std::string_view)>;
/** @brief Resolves the host's WASI SDK for all Mod C++ content targets.
 * @details Uses WASI_SDK_PATH or a digest-pinned package in the shared
 * toolchain cache. The caller stages the runtime subset before publishing.
 * @throws std::runtime_error if required tools cannot be prepared or the
 * build host is unsupported.
 * @param Request Inputs already selected for this operation.
 * @param Report Report supplied for the current operation.
 * @return A borrowed installation path. The caller must not modify it.
 */
std::vector<AuthorToolchain> DiscoverAuthorToolchains(const AuthorToolchainRequest& Request,
                                                      const AuthorToolchainProgress& Report);
} // namespace Mod::Platform
