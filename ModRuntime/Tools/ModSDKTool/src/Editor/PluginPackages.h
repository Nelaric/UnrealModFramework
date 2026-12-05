// Copyright (c) 2026 Nelaric Contributors
/** @file PluginPackages.h */
#pragma once

#include <filesystem>

namespace Mod::SDKTool
{
namespace fs = std::filesystem;

struct PluginPackages
{
	fs::path SDK;
	fs::path Development;
};
} // namespace Mod::SDKTool
