// Copyright (c) 2026 Nelaric Contributors
/** @file BundleInventory.h */
#pragma once

#include <filesystem>
#include <nlohmann/json.hpp>

namespace Mod::SDKTool
{
namespace fs = std::filesystem;
using Json = nlohmann::json;

class BundleInventory
{
public:
	/// Records the files and content digests in a publishable SDK directory.
	static Json Inventory(const fs::path& Root);
};
} // namespace Mod::SDKTool
