// Copyright (c) 2026 Nelaric Contributors
/** @file UETargetReceipt.h
 * @brief Reads Unreal target receipts for artifact verification.
 * @details Part of ModTool's host build tools.
 */
#pragma once

#include "HostBuild/ArchiveBuild/Request.h"

#include <filesystem>
#include <nlohmann/json.hpp>
#include <string_view>

namespace Mod::BuildTool
{
namespace fs = std::filesystem;
using Json = nlohmann::json;

/// Loads Unreal target receipts for artifact verification.
class UETargetReceipt
{
public:
	/** @brief Checks the owning binary against the build products in the UE
	 * receipt.
	 * @param Request Inputs already selected for this operation.
	 * @param TargetReceipt Target receipt supplied for the current operation.
	 * @param ProjectRoot Location used for the project.
	 */
	static void RequireUEBinary(const Request& Request, const Json& TargetReceipt, const fs::path& ProjectRoot);

	/** @brief Resolves a product path relative to the UE project when needed.
	 * @param ProjectRoot Location used for the project.
	 * @param Path Location used for the path.
	 * @return Path to the Unreal product path.
	 */
	static fs::path UEProductPath(const fs::path& ProjectRoot, std::string_view Path);
};
} // namespace Mod::BuildTool
