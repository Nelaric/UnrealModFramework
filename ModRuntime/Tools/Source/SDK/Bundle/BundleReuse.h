// Copyright (c) 2026 Nelaric Contributors
/** @file BundleReuse.h */
#pragma once

#include "SDK/Packaging/SDKRequest.h"

#include <nlohmann/json.hpp>

namespace Mod::SDKTool
{
using Json = nlohmann::json;

class BundleReuse
{
public:
	/// Opens a matching published version and returns its recorded result.
	static Json ReuseBundle(const SDKRequest& Request);
};
} // namespace Mod::SDKTool
