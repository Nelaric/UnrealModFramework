// Copyright (c) 2026 Nelaric Contributors
/** @file SDKProject.h
 * @brief Resolves project settings for the author SDK build.
 * @details Part of ModTool's SDK generation and packaging.
 */
#pragma once

#include <filesystem>
#include <nlohmann/json.hpp>

namespace Mod::SDKTool
{
struct SDKRequest;

/// Resolves project settings for the author SDK build.
class SDKProject
{
public:
	/** @brief Resolves SDK settings and inputs from existing UBT generations.
	 * @param Directory Directory used to resolve the paths for this operation.
	 * @param Profiles Profiles supplied for the current operation.
	 * @param Request Inputs already selected for this operation.
	 */
	static void Resolve(const std::filesystem::path& Directory, const nlohmann::json& Profiles, SDKRequest& Request);
};
} // namespace Mod::SDKTool
