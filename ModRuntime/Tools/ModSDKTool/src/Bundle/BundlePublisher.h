// Copyright (c) 2026 Nelaric Contributors
/** @file BundlePublisher.h */
#pragma once

#include "ModSDKTool/src/Build/SDKRequest.h"

#include <functional>

namespace Mod::SDKTool
{
class BundlePublisher
{
public:
	/// Rebuilds the SDK in its fixed directory, preserving the previous files on failure.
	static Json BuildCurrent(const fs::path& Output, const std::function<Json()>& Build);
};
} // namespace Mod::SDKTool
