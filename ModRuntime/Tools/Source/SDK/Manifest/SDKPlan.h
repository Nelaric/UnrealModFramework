// Copyright (c) 2026 Nelaric Contributors
/** @file SDKPlan.h */
#pragma once

#include "SDK/Packaging/SDKRequest.h"

#include <filesystem>
#include <nlohmann/json.hpp>
#include <string>

namespace Mod::SDKTool
{
namespace fs = std::filesystem;
using Json = nlohmann::json;

class SDKPlan
{
public:
	/// Hashes settings, contract, inputs and target identities into one key.
	static std::string FingerprintPlan(const SDKRequest& Request);
	/// Describes the requested SDK and what its build will verify.
	static Json MakeSDKPlan(const SDKRequest& Request);
};
} // namespace Mod::SDKTool
