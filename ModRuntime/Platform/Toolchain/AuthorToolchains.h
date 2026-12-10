// Copyright (c) 2026 Nelaric Contributors
#pragma once

#include <filesystem>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace Mod::Platform
{
struct AuthorToolchainRequest
{
	std::filesystem::path Engine;
	std::filesystem::path Dotnet;
	std::filesystem::path AutomationTool;
	std::filesystem::path WorkingDirectory;
};

struct AuthorToolchain
{
	std::string Name;
	std::filesystem::path Root;
};

using AuthorToolchainProgress = std::function<void(std::string_view)>;
std::vector<AuthorToolchain> DiscoverAuthorToolchains(const AuthorToolchainRequest& Request,
                                                      const AuthorToolchainProgress& Report);
} // namespace Mod::Platform
