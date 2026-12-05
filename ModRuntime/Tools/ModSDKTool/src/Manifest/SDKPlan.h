// Copyright (c) 2026 Nelaric Contributors
/** @file SDKPlan.h */
#pragma once

#include "ModSDKTool/src/Build/SDKRequest.h"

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
	static std::string FingerprintPlan(const SDKRequest& Request);
	static Json MakeSDKPlan(const SDKRequest& Request);
};
} // namespace Mod::SDKTool
