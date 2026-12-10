// Copyright (c) 2026 Nelaric Contributors
/** @file ModPackageBuilder.h */
#pragma once

#include "CoreMinimal.h"

class FJsonObject;

namespace Mod::Editor
{
#if PLATFORM_MAC
inline constexpr TCHAR MacHeadlessEditorArguments[] = TEXT("-skipminspeccheck -buildmachine -notracethreading");
#endif

/// Inputs for one build.
struct FModPackageRequest
{
	FString ProjectName;
	FString ModVersion;
	FString OutputFile;
	FString ExtensionsFile;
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
	/// Returns the wire request.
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
