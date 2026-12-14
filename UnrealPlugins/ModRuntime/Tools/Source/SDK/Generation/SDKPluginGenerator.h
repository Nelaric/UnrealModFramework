// Copyright (c) 2026 Nelaric Contributors
/** @file SDKPluginGenerator.h
 * @brief Generates the files of the author SDK plugin.
 * @details Part of ModTool's SDK generation and packaging.
 */
#pragma once

#include "SDK/Packaging/SDKRequest.h"

#include <filesystem>

namespace Mod::SDKTool
{
namespace fs = std::filesystem;

/// Generates the files of the author SDK plugin.
class SDKPluginGenerator
{
public:
	/** @brief Generates UE SDK source from supported, already resolved
	 * projections.
	 * @param Request Inputs already selected for this operation.
	 * @param Directory Directory used to resolve the paths for this operation.
	 * @param bGameHost Whether to apply the game host behavior.
	 */
	static void GenerateSDKPlugin(const SDKRequest& Request, const fs::path& Directory, bool bGameHost);
};
} // namespace Mod::SDKTool
