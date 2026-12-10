// Copyright (c) 2026 Nelaric Contributors
/** @file ModuleInput.h
 * @brief Describes a module and its selected translation units.
 * @details Part of ModTool's declaration analysis.
 */
#pragma once

#include <filesystem>
#include <string>
#include <vector>

namespace Mod::HeaderTool
{
namespace fs = std::filesystem;

/// The roots, compile units and export policy for one UBT module.
struct ModuleInput
{
	/// Name by which this record is identified in declaration generation.
	std::string Name;
	/// Filesystem location for root used by the module input.
	fs::path Root;
	/// Collection of translation units tracked by the module input.
	std::vector<fs::path> TranslationUnits;
	/// Flag consulted when handling C++ exports in the module input.
	bool bCppExports = true;

	/** @brief Header spelling relative to the owner's UE include directories.
	 * @param File Filesystem path supplied as file for the module input.
	 * @return Text result for header include.
	 */
	std::string HeaderInclude(const fs::path& File) const;
};
} // namespace Mod::HeaderTool
