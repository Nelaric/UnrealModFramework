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
/// Finds or provisions the native toolchains for this authoring host.
std::vector<AuthorToolchain> DiscoverAuthorToolchains(const AuthorToolchainRequest& Request,
                                                      const AuthorToolchainProgress& Report);
} // namespace Mod::Platform
