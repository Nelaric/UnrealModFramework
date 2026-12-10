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
/// Resolved Unreal and .NET paths used to provision host toolchains.
struct AuthorToolchainRequest
{
	/// Unreal Engine installation used by the selected build.
	std::filesystem::path Engine;
	/// Filesystem location for dotnet used by the author toolchain request.
	std::filesystem::path Dotnet;
	/** @brief Filesystem location for automation tool used by the author toolchain
	 * request.
	 */
	std::filesystem::path AutomationTool;
	/// Filesystem location for working used by the author toolchain request.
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
/** @brief Resolves compiler roots for a copy-ready author SDK.
 * @details On Windows resolves both Windows and engine-matched Linux
 * toolchains, preparing SDK dependencies when needed. On macOS verifies
 * xcrun can find the SDK compiler and returns no roots to copy.
 * @throws std::runtime_error if required tools cannot be prepared or the
 * build host is unsupported.
 * @param Request Inputs already selected for this operation.
 * @param Report Report supplied for the current operation.
 * @return The discover author toolchains selected for the native host tools.
 */
std::vector<AuthorToolchain> DiscoverAuthorToolchains(const AuthorToolchainRequest& Request,
                                                      const AuthorToolchainProgress& Report);
} // namespace Mod::Platform
