// Copyright (c) 2026 Nelaric Contributors
/** @file BundleAssembly.h
 * @brief Assembles the files and metadata of an SDK bundle.
 * @details Part of ModTool's SDK generation and packaging.
 */
#pragma once

#include "SDK/Packaging/SDKRequest.h"

#include <filesystem>
#include <functional>
#include <nlohmann/json.hpp>
#include <string>

namespace Mod::SDKTool
{
namespace fs = std::filesystem;
using Json = nlohmann::json;

/// Assembles the files and metadata of an SDK bundle.
class BundleAssembly
{
public:
	/** @brief Populates a staged bundle with validated data and generated files.
	 * @param Request Inputs already selected for this operation.
	 * @param Bundle Bundle supplied for the current operation.
	 */
	static void WriteSDKArtifacts(const SDKRequest& Request, const fs::path& Bundle);
	/**
	 * @brief Inventories the artifacts and commits the bundle's manifest.
	 * @param BeforePublish Optional check called before writing the manifest.
	 * @param Request Inputs already selected for this operation.
	 * @param Bundle Bundle supplied for the current operation.
	 * @param Plugin Plugin supplied for the current operation.
	 * @param GameVerification Game verification supplied for the current
	 * operation.
	 * @return JSON result for write bundle manifest.
	 */
	static Json WriteBundleManifest(const SDKRequest& Request, const fs::path& Bundle, const std::string& Plugin,
	                                const Json& GameVerification, const std::function<void()>& BeforePublish);
};
} // namespace Mod::SDKTool
