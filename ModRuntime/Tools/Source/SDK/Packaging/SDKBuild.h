// Copyright (c) 2026 Nelaric Contributors
/** @file SDKBuild.h
 * @brief Runs the reproducible author SDK build workflow.
 * @details Part of ModTool's SDK generation and packaging.
 */
#pragma once

#include "SDK/Packaging/SDKRequest.h"

#include <filesystem>
#include <functional>
#include <nlohmann/json.hpp>

namespace Mod::SDKTool
{
namespace fs = std::filesystem;
using Json = nlohmann::json;

/// Owns one validated SDK build request and its resolved plan.
class SDKBuild
{
public:
	/** @brief Resolves SDK settings and build products in the given game
	 * directory.
	 * @param Directory Directory used to resolve the paths for this operation.
	 */
	explicit SDKBuild(const fs::path& Directory);
	/** @brief Resolves the requested Editor and Game contract generations.
	 * @param Directory Directory used to resolve the paths for this operation.
	 * @param PublicationRoot Location used for the publication.
	 * @param Profiles Profiles supplied for the current operation.
	 * @param Publication Publication supplied for the current operation.
	 */
	SDKBuild(const fs::path& Directory, fs::path PublicationRoot, Json Profiles, SDKPublication Publication);

	/** @brief Resolves native plans and public headers without compiling
	 * libraries.
	 * @return JSON result for plan.
	 */
	Json Plan();
	/** @brief Builds native libraries and plugins and publishes the SDK bundle.
	 * @param VerifyGame Callback used to handle verify game during the operation.
	 * @param BeforePublish Callback used to handle before publish during the
	 * operation.
	 * @param CancellationFile Location used for the cancellation.
	 * @return JSON result for build.
	 */
	Json Build(const std::function<Json(const fs::path&, const Json&)>& VerifyGame = {},
	           const std::function<void()>& BeforePublish = {}, const fs::path& CancellationFile = {});

private:
	/** @brief Reads the request used by the SDK build.
	 * @param Directory Directory used to resolve the paths for this operation.
	 * @param Publication Publication supplied for the current operation.
	 * @return SDK request result for request.
	 */
	SDKRequest ReadRequest(const fs::path& Directory, SDKPublication Publication) const;

	/// Filesystem location for publication used by the SDK build.
	fs::path PublicationRoot;
	/// Records the profiles selected for the SDK build.
	Json Profiles;
	/// Records the request selected for the SDK build.
	SDKRequest Request;
};
} // namespace Mod::SDKTool
