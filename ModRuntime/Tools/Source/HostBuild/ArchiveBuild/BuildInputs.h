// Copyright (c) 2026 Nelaric Contributors
/** @file BuildInputs.h
 * @brief Collects the inputs that participate in a host build.
 * @details Part of ModTool's host build tools.
 */
#pragma once

#include "HostBuild/ArchiveBuild/Request.h"

#include <filesystem>
#include <map>
#include <nlohmann/json.hpp>
#include <string>

namespace Mod::BuildTool
{
namespace fs = std::filesystem;
using Json = nlohmann::json;

/// Resolves and fingerprints the inputs a native archive depends on.
class BuildInputs
{
public:
	/** @brief Adds the current digest of a required file to the request.
	 * @param Request Inputs already selected for this operation.
	 * @param Path Filesystem path supplied as path for the build inputs.
	 */
	static void AddInput(Request& Request, const fs::path& Path);
	/** @brief Returns the first stale directory watch, or an empty path if
	 * current.
	 * @param Directories Directories supplied for the current operation.
	 * @return Path to the changed watched directory.
	 */
	static fs::path ChangedWatchedDirectory(const Json& Directories);
	/** @brief Validates the host context and generation manifest before any build.
	 * @param ContextPath Location used for the context.
	 * @param ManifestPath Location used for the manifest.
	 * @return Request result for request.
	 */
	static Request ReadRequest(const fs::path& ContextPath, const fs::path& ManifestPath);
	/** @brief Returns the input list associated with the build inputs.
	 * @param Inputs Inputs supplied for the current operation.
	 * @return JSON result for input list.
	 */
	static Json InputList(const std::map<fs::path, std::string>& Inputs);
	/** @brief Hashes the path and content identities in deterministic order.
	 * @param Inputs Inputs supplied for the current operation.
	 * @return Text result for fingerprint.
	 */
	static std::string Fingerprint(const std::map<fs::path, std::string>& Inputs);

private:
	/** @brief Validates the generation inputs for the build inputs.
	 * @param Request Inputs already selected for this operation.
	 */
	static void ValidateGenerationInputs(Request& Request);
};
} // namespace Mod::BuildTool
