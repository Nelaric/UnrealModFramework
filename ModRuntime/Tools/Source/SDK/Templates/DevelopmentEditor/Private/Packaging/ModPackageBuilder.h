// Copyright (c) 2026 Nelaric Contributors
/** @file ModPackageBuilder.h
 * @brief Coordinates portable content and WASM packaging for one project.
 * @details Part of ModTool's author SDK templates.
 */
#pragma once

#include "CoreMinimal.h"

class FJsonObject;

/// Shared author request format and commandlet packaging workflow.
namespace Mod::Editor
{
/// Inputs for one build.
struct FModPackageRequest
{
	/// Author project name. Build requests call this field pluginName.
	FString ProjectName;
	/// Version recorded in the authored Mod package.
	FString ModVersion;
	/// Destination archive path selected for the package.
	FString OutputFile;
	/// Path of the extension declarations included in the package.
	FString ExtensionsFile;
	/// Timeout for packaging work, in minutes.
	int32 TimeoutMinutes = 120;

	/** @brief Resolves the package inputs for the open project.
	 * @param OutRequest Receives the version, paths and project identity.
	 * @param OutError Diagnostic if no version or output path is available.
	 * @validation Delegates project and SDK checks to Validate.
	 * @return True when the request can be sent to the commandlet.
	 * @failure Discard OutRequest.
	 */
	static bool ForProject(FModPackageRequest& OutRequest, FText& OutError);
	/** @brief Reads the eight-field commandlet packaging request.
	 * @param File The request JSON path.
	 * @param OutRequest Receives the validated project inputs on success.
	 * @param OutError The failure explanation.
	 * @validation Bounds the file and checks its schema. The legacy
	 * cookTarget must be empty or name a supported game target. It is
	 * discarded. Validate checks the project and SDK.
	 * @return Whether the request is valid.
	 * @failure OutRequest stays unchanged.
	 */
	static bool Read(const FString& File, FModPackageRequest& OutRequest, FText& OutError);
	/** @brief Returns the wire request.
	 * @return JSON object carrying the resolved packaging inputs.
	 */
	TSharedRef<FJsonObject> ToJson() const;
	/** @brief Checks the author project and release SDK.
	 * @param OutError The failure explanation.
	 * @validation Checks project identity, SDK presence, timeout, version
	 * and output path without creating any files.
	 * @return Whether packaging can begin.
	 */
	bool Validate(FText& OutError) const;
};

/// Publishes one archive with portable assets, a WASM program or both.
class FModPackageBuilder
{
public:
	/** @brief Builds a GUID-based archive from an interactive or automated
	 * request.
	 * @param Request Project inputs shared by all target platforms.
	 * @param WorkDirectory Private task directory.
	 * @param OutResult Receives the artifact metadata or an error.
	 * @validation Rechecks project paths at build time and delegates identity
	 * resolution to StageProjectContent.
	 * @sideeffects A first build may persist a GUID in the author project's
	 * DefaultGame.ini.
	 * @failure The workspace and established identity remain available for
	 * diagnosis and retries.
	 * @return True when the requested package has been published.
	 */
	static bool Build(const FModPackageRequest& Request, const FString& WorkDirectory,
	                  TSharedRef<FJsonObject> OutResult);
};
} // namespace Mod::Editor
