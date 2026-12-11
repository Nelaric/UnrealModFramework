// Copyright (c) 2026 Nelaric Contributors
/** @file ModPackageBuilder.h
 * @brief Coordinates cooking, compilation, and Mod archive creation.
 * @details Part of ModTool's author SDK templates.
 */
#pragma once

#include "CoreMinimal.h"

class FJsonObject;

namespace Mod::Editor
{
#if PLATFORM_MAC
/// Additional flags used to run the macOS packaging Editor unattended.
inline constexpr TCHAR MacHeadlessEditorArguments[] = TEXT("-skipminspeccheck -buildmachine -notracethreading");
#endif

/// Inputs for one build.
struct FModPackageRequest
{
	/// Project name used to select the authoring inputs.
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
	 * @param OutRequest The resolved build inputs.
	 * @param OutError The failure explanation.
	 * @return Whether the inputs are valid.
	 */
	static bool ForProject(FModPackageRequest& OutRequest, FText& OutError);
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
	 * @return Whether cooking can begin.
	 */
	bool Validate(FText& OutError) const;
};

/// Builds the native and cooked payloads for a complete Mod package.
class FModPackageBuilder
{
public:
	/** @brief Submits one source snapshot and commits the verified package.
	 * @param Request The validated inputs.
	 * @param WorkDirectory This task's private output directory.
	 * @param OutResult The machine-readable build result.
	 * @return Whether the package was committed.
	 */
	static bool Build(const FModPackageRequest& Request, const FString& WorkDirectory,
	                  TSharedRef<FJsonObject> OutResult);
};
} // namespace Mod::Editor
