// Copyright (c) 2026 Nelaric Contributors
/** @file HostPlan.h
 * @brief Resolves a host build request into compilation actions.
 * @details Part of ModTool's host build tools.
 */
#pragma once

#include "HostBuild/ArchiveBuild/Request.h"

#include <nlohmann/json.hpp>

namespace Mod::BuildTool
{
using Json = nlohmann::json;

/// Resolves a host build request into compilation actions.
class HostPlan
{
public:
	/** @brief Describes work and checks whether the previous archive can be
	 * reused.
	 * @param Request Inputs already selected for this operation.
	 * @return JSON result for plan.
	 */
	static Json MakePlan(const Request& Request);
	/** @brief Requires the archive and successful build receipt to be current.
	 * @param Request Inputs already selected for this operation.
	 * @return JSON result for current host plan.
	 */
	static Json CurrentHostPlan(const Request& Request);
};
} // namespace Mod::BuildTool
