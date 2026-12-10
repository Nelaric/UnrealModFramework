// Copyright (c) 2026 Nelaric Contributors
/** @file LinkReceiptVerifier.h
 * @brief Checks receipts against the linked host outputs.
 * @details Part of ModTool's host build tools.
 */
#pragma once

#include "HostBuild/ArchiveBuild/Request.h"

#include <filesystem>
#include <nlohmann/json.hpp>
#include <string>

namespace Mod::BuildTool
{
namespace fs = std::filesystem;
using Json = nlohmann::json;

/// Checks receipts against the linked host outputs.
class LinkReceiptVerifier
{
public:
	/** @brief Verifies that the linked image matches this archive's link witness.
	 * @param Request Inputs already selected for this operation.
	 * @param Plan Plan supplied for the current operation.
	 * @param LinkPath Location used for the link.
	 * @param Record Record supplied for the current operation.
	 * @param LinkHash Link hash supplied for the current operation.
	 * @return JSON result for verify link.
	 */
	static Json VerifyLink(const Request& Request, const Json& Plan, const fs::path& LinkPath, const Json& Record,
	                       const std::string& LinkHash);
};
} // namespace Mod::BuildTool
