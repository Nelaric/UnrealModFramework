// Copyright (c) 2026 Nelaric Contributors
/** @file FullView.h
 * @brief Describes the complete declaration view used by generation.
 * @details Part of ModTool's declaration analysis.
 */
#pragma once

#include "Analysis/Declarations/Generation/APIExport.h"

#include <set>
#include <string>
#include <vector>

namespace Mod::HeaderTool
{
/// Collects public methods and permissions exposed by a full type view.
struct FullView
{
	/// Collection of permissions tracked by the full view.
	std::set<std::string> Permissions;
	/// Collection of members tracked by the full view.
	std::vector<APIExport> Members;
};
} // namespace Mod::HeaderTool
