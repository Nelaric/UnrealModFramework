// Copyright (c) 2026 Nelaric Contributors
/** @file SDKViewWriter.h */
#pragma once

#include "Analysis/Declarations/Generation/GenerationModel.h"

#include <map>
#include <string>

namespace Mod::HeaderTool
{
using Files = std::map<std::string, std::string>;

class SDKViewWriter
{
public:
	/// Adds SDK-facing declarations to the generation's file batch.
	static void WriteSDK(const GenerationModel& Model, Files& Files);
};
} // namespace Mod::HeaderTool
