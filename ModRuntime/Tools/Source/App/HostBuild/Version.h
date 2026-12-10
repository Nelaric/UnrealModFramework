// Copyright (c) 2026 Nelaric Contributors
/** @file Version.h
 * @brief Provides host tool version information for CLI reporting.
 * @details Part of ModTool's command-line interface.
 */
#pragma once

#include <string_view>

namespace Mod::BuildTool
{
/// Provides host tool version information for CLI reporting.
class Version
{
public:
	/// Version of the command and artifact verification implementation.
	static constexpr std::string_view ToolVersion = "0.3.0";
};
} // namespace Mod::BuildTool
