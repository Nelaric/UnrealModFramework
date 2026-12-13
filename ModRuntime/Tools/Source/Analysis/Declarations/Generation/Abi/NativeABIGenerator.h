// Copyright (c) 2026 Nelaric Contributors
/** @file NativeABIGenerator.h
 * @brief Emits the native ABI surface from resolved exports.
 * @details Part of ModTool's declaration analysis.
 */
#pragma once

#include "Analysis/Declarations/Generation/GenerationModel.h"

#include <map>
#include <nlohmann/json.hpp>
#include <string>

namespace Mod::HeaderTool
{
/// Renders the internal game bridge and the projected wasm32 contract.
class NativeABIGenerator
{
public:
	/** @brief Emits in-process game bindings and WASM operation metadata.
	 * The in-process ABI is not a guest entry point.
	 * @param Model Model supplied for the current operation.
	 * @param Files Files supplied for the current operation.
	 * @param ContractHash Contract hash supplied for the current operation.
	 * @param ProjectionHash Projection hash supplied for the current operation.
	 * @param Lifecycle Lifecycle supplied for the current operation.
	 * @return JSON result for write native ABI.
	 */
	static nlohmann::json WriteNativeABI(const GenerationModel& Model, std::map<std::string, std::string>& Files,
	                                     const std::string& ContractHash, const std::string& ProjectionHash,
	                                     const nlohmann::json& Lifecycle);
};
} // namespace Mod::HeaderTool
