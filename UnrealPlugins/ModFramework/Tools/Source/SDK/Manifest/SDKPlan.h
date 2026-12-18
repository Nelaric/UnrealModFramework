// Copyright (c) 2026 Nelaric Contributors
/** @file SDKPlan.h
 * @brief Describes the files and steps needed to assemble an SDK.
 * @details Part of ModTool's SDK generation and packaging.
 */
#pragma once

#include "SDK/Packaging/SDKRequest.h"

#include <filesystem>
#include <nlohmann/json.hpp>
#include <string>

namespace Mod::SDKTool
{
namespace fs = std::filesystem;
using Json = nlohmann::json;

/// Describes the files and steps needed to assemble an SDK.
class SDKPlan
{
public:
	/** @brief Describe all registered authoring adapters shared by the selected
	 * targets.
	 * @param Request Validated producer contract, borrowed for this call.
	 * @return Relocatable authoring metadata keyed by executor ID.
	 */
	static Json Authoring(const SDKRequest& Request);

	/** @brief Hashes settings, contract, inputs and target identities into one
	 * key.
	 * @param Request Inputs already selected for this operation.
	 * @return Text result for fingerprint plan.
	 */
	static std::string FingerprintPlan(const SDKRequest& Request);
	/** @brief Describes the requested SDK and what its build will verify.
	 * @param Request Inputs already selected for this operation.
	 * @return JSON result for SDK plan.
	 */
	static Json MakeSDKPlan(const SDKRequest& Request);
};
} // namespace Mod::SDKTool
