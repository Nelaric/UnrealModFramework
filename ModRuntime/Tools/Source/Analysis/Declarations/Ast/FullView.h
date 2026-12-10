// Copyright (c) 2026 Nelaric Contributors
/** @file FullView.h */
#pragma once

#include "Analysis/Declarations/Generation/API.h"

#include <set>
#include <string>
#include <vector>

namespace Mod::HeaderTool
{
/// Collects public methods and permissions exposed by a full type view.
struct FullView
{
	std::set<std::string> Permissions;
	std::vector<API> Members;
};
} // namespace Mod::HeaderTool
