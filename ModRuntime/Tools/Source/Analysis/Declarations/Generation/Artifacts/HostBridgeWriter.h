// Copyright (c) 2026 Nelaric Contributors
/** @file HostBridgeWriter.h
 * @brief Renders the host-side bridge for generated declarations.
 * @details Part of ModTool's declaration analysis.
 */
#pragma once

#include "Analysis/Declarations/Generation/GenerationModel.h"

#include <map>
#include <string>

namespace Mod::HeaderTool
{
using Files = std::map<std::string, std::string>;

/// Renders the host-side bridge for generated declarations.
class HostBridgeWriter
{
public:
	/** @brief Adds the UE host implementation of the published native contract.
	 * @param Model Model supplied for the current operation.
	 * @param ContractHash Contract hash supplied for the current operation.
	 * @param Files Files supplied for the current operation.
	 */
	static void WriteHost(const GenerationModel& Model, const std::string& ContractHash, Files& Files);
};
} // namespace Mod::HeaderTool
