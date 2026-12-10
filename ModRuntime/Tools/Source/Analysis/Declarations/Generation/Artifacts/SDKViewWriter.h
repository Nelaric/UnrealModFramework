// Copyright (c) 2026 Nelaric Contributors
/** @file SDKViewWriter.h
 * @brief Emits the typed SDK view for a resolved API.
 * @details Part of ModTool's declaration analysis.
 */
#pragma once

#include "Analysis/Declarations/Generation/GenerationModel.h"

#include <map>
#include <string>

namespace Mod::HeaderTool
{
using Files = std::map<std::string, std::string>;

/// Emits the typed SDK view for a resolved API.
class SDKViewWriter
{
public:
	/** @brief Adds SDK-facing declarations to the generation's file batch.
	 * @param Model Model supplied for the current operation.
	 * @param Files Files supplied for the current operation.
	 */
	static void WriteSDK(const GenerationModel& Model, Files& Files);
};
} // namespace Mod::HeaderTool
