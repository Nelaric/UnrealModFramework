// Copyright (c) 2026 Nelaric Contributors
/** @file ModPackageBuilder.h
 * @brief Coordinates cooking, compilation, and Mod archive creation.
 * @details Part of ModTool's author SDK templates.
 */
#pragma once

#include "CoreMinimal.h"
#include "ModPackageFormat.h"

class FJsonObject;

/// Shared author request format and commandlet packaging workflow.
namespace Mod::Editor
{
#if PLATFORM_MAC
/// Additional flags used to run the macOS packaging Editor unattended.
inline constexpr TCHAR MacHeadlessEditorArguments[] = TEXT("-skipminspeccheck -buildmachine -notracethreading");
#endif

/// Inputs for one build.
struct FModPackageRequest
{
	/// Author project name. Build requests call this field pluginName.
	FString ProjectName;
	/// Version recorded in the authored Mod package.
	FString ModVersion;
	/// Native target for fixed cooks. Portable assets omit it.
	const PackageWire::FModCookTarget* CookTarget = nullptr;
	/// Destination archive path selected for the package.
	FString OutputFile;
	/// Path of the extension declarations included in the package.
	FString ExtensionsFile;
	/// Timeout for packaging work, in minutes.
	int32 TimeoutMinutes = 120;

	/** @brief Decide whether to show the native target picker.
	 * @param bRequired True for a fixed SDK with at least one Mod asset root.
	 * @param OutError Receives the input discovery error on failure.
	 * @return Whether the target requirement was determined.
	 */
	static bool GetCookTargetRequirement(bool& bRequired, FText& OutError);
	/** @brief Resolves the package inputs for the open project.
	 * @param Target Native target or null for automatic packaging.
	 * @param OutRequest The resolved build inputs.
	 * @param OutError The failure explanation.
	 * @return Whether the inputs are valid.
	 */
	static bool ForProject(const PackageWire::FModCookTarget* Target, FModPackageRequest& OutRequest, FText& OutError);
	/** @brief Reads a versioned build request.
	 * @param File The request JSON path.
	 * @param OutRequest The resolved inputs.
	 * @param OutError The failure explanation.
	 * @return Whether the request is valid.
	 */
	static bool Read(const FString& File, FModPackageRequest& OutRequest, FText& OutError);
	/** @brief Returns the wire request.
	 * @return JSON object carrying the resolved packaging inputs.
	 */
	TSharedRef<FJsonObject> ToJson() const;
	/** @brief Checks the author project and release SDK.
	 * @param OutError The failure explanation.
	 * @return Whether packaging can begin.
	 */
	bool Validate(FText& OutError) const;
};

/// Combines executor files with portable or native Mod content.
class FModPackageBuilder
{
public:
	/** @brief Builds a GUID-based archive from an interactive or automated
	 * request.
	 * @param Request Author project inputs and output location.
	 * @param WorkDirectory Private task directory.
	 * @param OutResult Receives the artifact metadata or an error.
	 * @validation Resolves the project identity and discovers saved Mod
	 * entry points before staging their dependencies.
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
