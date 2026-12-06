// Copyright (c) 2026 Nelaric Contributors
/** @file BundlePublisher.h */
#pragma once

#include "ModSDKTool/src/Build/SDKRequest.h"

#include <filesystem>

namespace Mod::SDKTool
{
namespace fs = std::filesystem;

class BundlePublisher
{
public:
	/// Selects an unused version directory under the platform output.
	static fs::path NextVersion(const fs::path& Platform);

	/// Atomically records the completed version for the platform.
	static void RecordCurrent(const fs::path& Platform, const SDKRequest& Request);
};
} // namespace Mod::SDKTool
