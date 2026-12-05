// Copyright (c) 2026 Nelaric Contributors
/** @file BundleReuse.h */
#pragma once

#include "ModSDKTool/src/Build/SDKRequest.h"

#include <nlohmann/json.hpp>

namespace Mod::SDKTool
{
using Json = nlohmann::json;

class BundleReuse
{
public:
	static Json ReuseBundle(const SDKRequest& Request);
};
} // namespace Mod::SDKTool
