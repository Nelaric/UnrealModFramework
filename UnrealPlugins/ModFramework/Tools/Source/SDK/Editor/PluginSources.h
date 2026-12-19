// Copyright (c) 2026 Nelaric Contributors
/** @file PluginSources.h
 * @brief Writes embedded development plugin sources to the SDK.
 * @details Part of ModTool's SDK generation and packaging.
 */
#pragma once

#include "SDK/Packaging/SDKRequest.h"

#include <filesystem>

namespace Mod::SDKTool
{
namespace fs = std::filesystem;

/// Writes embedded development plugin sources to the SDK.
class PluginSources
{
public:
	/// Records the development plugin name selected for the plugin sources.
	static constexpr char DevelopmentPluginName[] = "ModDevelopmentSDKEditor";
	/// Records the development module name selected for the plugin sources.
	static constexpr char DevelopmentModuleName[] = "DevelopmentEditor";

	/// Shared format module compiled into the author SDK and the host game.
	static constexpr char ContentFormatModuleName[] = "ModContentFormat";
	/// Contract installed beside the editor plugin that owns the packager.
	static constexpr char HostContentResource[] = "Resources/HostContentContract.json";

	/** @brief Renders the UE plugin source for the selected SDK use case.
	 * @param Request Inputs already selected for this operation.
	 * @param Source Filesystem path supplied as source for the plugin sources.
	 * @param bGameHost Whether to apply the game host behavior.
	 */
	static void PrepareSDKSource(const SDKRequest& Request, const fs::path& Source, bool bGameHost = false);
	/** @brief Writes the embedded development editor plugin to Source.
	 * @pre Source must not exist when called.
	 * @param Request Borrowed SDK contract for a paired plugin, null for
	 * standalone tools.
	 * @throws std::runtime_error if the catalog dependency or source cannot be
	 * staged.
	 * @return Path to the generated plugin descriptor.
	 * @param Source Filesystem path supplied as source for the plugin sources.
	 */
	static fs::path PrepareDevelopmentSource(const fs::path& Source, const SDKRequest* Request);
};
} // namespace Mod::SDKTool
