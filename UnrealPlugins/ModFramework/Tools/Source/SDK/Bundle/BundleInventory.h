// Copyright (c) 2026 Nelaric Contributors
/** @file BundleInventory.h
 * @brief Records the files and digests belonging to an SDK bundle.
 * @details Part of ModTool's SDK generation and packaging.
 */
#pragma once

#include <filesystem>
#include <nlohmann/json.hpp>

namespace Mod::SDKTool
{
namespace fs = std::filesystem;
using Json = nlohmann::json;

/// Records the files and digests belonging to an SDK bundle.
class BundleInventory
{
public:
	/** @brief Records the files and content digests in a publishable SDK
	 * directory.
	 * @param Root Filesystem directory supplied as root for the bundle inventory.
	 * @return JSON result for inventory.
	 */
	static Json Inventory(const fs::path& Root);
};
} // namespace Mod::SDKTool
