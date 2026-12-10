// Copyright (c) 2026 Nelaric Contributors
/** @file NativeABIGenerator.h */
#pragma once

#include "Analysis/Declarations/Generation/GenerationModel.h"

#include <map>
#include <nlohmann/json.hpp>
#include <string>

namespace Mod::HeaderTool
{
/// Renders the versioned C ABI shared between host and native Mod code.
class NativeABIGenerator
{
public:
	/// Emits a C-only client boundary, host endpoints, and connection metadata.
	static nlohmann::json WriteNativeABI(const GenerationModel& Model, std::map<std::string, std::string>& Files,
	                                     const std::string& ContractHash, const std::string& ProjectionHash,
	                                     const nlohmann::json& Lifecycle);
};
} // namespace Mod::HeaderTool
