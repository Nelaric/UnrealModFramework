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
/// Publisher paths for archive discovery and private extraction.
struct AuthorToolchainRequest
{
	/// Absolute path to the game project directory.
	std::filesystem::path WorkingDirectory;
	/// Empty, exclusively owned directory that outlives SDK staging.
	std::filesystem::path Workspace;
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
 * @details Resolves a cached, bundled or downloaded official archive.
 * @pre The caller owns an empty workspace and removes it after staging.
 * @validation Verifies the complete archive against its pinned SHA-256
 * before extraction. Staging checks the required SDK components.
 * @throws std::runtime_error if required tools cannot be prepared or the
 * build host is unsupported.
 * @param Request Inputs already selected for this operation.
 * @param Report Report supplied for the current operation.
 * @return A verified installation inside the supplied workspace.
 */
std::vector<AuthorToolchain> DiscoverAuthorToolchains(const AuthorToolchainRequest& Request,
                                                      const AuthorToolchainProgress& Report);
} // namespace Mod::Platform
