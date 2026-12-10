// Copyright (c) 2026 Nelaric Contributors
/** @file HostPlan.h */
#pragma once

#include "HostBuild/ArchiveBuild/Request.h"

#include <nlohmann/json.hpp>

namespace Mod::BuildTool
{
using Json = nlohmann::json;

class HostPlan
{
public:
	/// Describes work and checks whether the previous archive can be reused.
	static Json MakePlan(const Request& Request);
	/// Requires the archive and successful build receipt to be current.
	static Json CurrentHostPlan(const Request& Request);
};
} // namespace Mod::BuildTool
