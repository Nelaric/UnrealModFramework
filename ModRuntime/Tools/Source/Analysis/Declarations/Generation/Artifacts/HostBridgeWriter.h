// Copyright (c) 2026 Nelaric Contributors
/** @file HostBridgeWriter.h */
#pragma once

#include "Analysis/Declarations/Generation/GenerationModel.h"

#include <map>
#include <string>

namespace Mod::HeaderTool
{
using Files = std::map<std::string, std::string>;

class HostBridgeWriter
{
public:
	/// Adds the UE host implementation of the published native contract.
	static void WriteHost(const GenerationModel& Model, const std::string& ContractHash, Files& Files);
};
} // namespace Mod::HeaderTool
