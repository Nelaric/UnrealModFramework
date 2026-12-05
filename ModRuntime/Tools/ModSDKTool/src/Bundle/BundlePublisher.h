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
	static bool ValidateCurrentDestination(const fs::path& Platform);
	static void Publish(const SDKRequest& Request, const fs::path& Stage);
};
} // namespace Mod::SDKTool
