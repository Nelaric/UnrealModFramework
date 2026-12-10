// Copyright (c) 2026 Nelaric Contributors
/** @file HeaderDocReport.h
 * @brief Collects header declarations for the native tool's doc report.
 */
#pragma once

#include <filesystem>
#include <nlohmann/json.hpp>

namespace Mod::HeaderTool
{
/// Collects declaration evidence from an existing UBT analysis request.
class HeaderDocReport
{
public:
	/** @brief Reads one UBT variant and collects its header documentation.
	 * @param RequestFile Existing UHT generation request.
	 * @param PluginRoot Installed plugin root used for source locations.
	 * @return JSON evidence with declarations, coverage and parse failures.
	 */
	static nlohmann::json Scan(const std::filesystem::path& RequestFile, const std::filesystem::path& PluginRoot);
};
} // namespace Mod::HeaderTool
