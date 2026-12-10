// Copyright (c) 2026 Nelaric Contributors
/** @file AuthorToolchains.h */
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
	std::filesystem::path Engine;
	std::filesystem::path Dotnet;
	std::filesystem::path AutomationTool;
	std::filesystem::path WorkingDirectory;
};

/// A toolchain name and the directory staged into the author SDK.
struct AuthorToolchain
{
	std::string Name;
	std::filesystem::path Root;
};

using AuthorToolchainProgress = std::function<void(std::string_view)>;
/** @brief Resolves compiler roots for a copy-ready author SDK.
 * @details On Windows resolves both Windows and engine-matched Linux
 * toolchains, preparing SDK dependencies when needed. On macOS verifies
 * xcrun can find the SDK compiler and returns no roots to copy.
 * @throws std::runtime_error if required tools cannot be prepared or the
 * build host is unsupported.
 */
std::vector<AuthorToolchain> DiscoverAuthorToolchains(const AuthorToolchainRequest& Request,
                                                      const AuthorToolchainProgress& Report);
} // namespace Mod::Platform
