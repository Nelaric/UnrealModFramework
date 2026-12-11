// Copyright (c) 2026 Nelaric Contributors
/** @file Version.h
 * @brief Provides host tool version information for CLI reporting.
 * @details Part of ModTool's command-line interface.
 */
#pragma once

#include <string_view>

namespace Mod::BuildTool
{
/// Version recorded in host build output and artifact fingerprints.
inline constexpr std::string_view ToolVersion = "0.3.0";
} // namespace Mod::BuildTool
