// Copyright (c) 2026 Nelaric Contributors
/** @file SDKInputs.h
 * @brief Resolves the files needed to build the selected SDK.
 * @details Part of ModTool's SDK generation and packaging.
 */
#pragma once

#include "SDK/Packaging/SDKRequest.h"

#include <filesystem>

namespace Mod::SDKTool
{
namespace fs = std::filesystem;

/// Resolves the files needed to build the selected SDK.
class SDKInputs
{
public:
	/** @brief Records the input file's canonical path and content digest.
	 * @param Request Inputs already selected for this operation.
	 * @param File Filesystem path supplied as file for the SDK inputs.
	 */
	static void AddInput(SDKRequest& Request, const fs::path& File);

	/** @brief Freezes the public artifacts consumed by this build.
	 * @param Request Inputs already selected for this operation.
	 * @param Directory Directory used to resolve the paths for this operation.
	 */
	static void SnapshotArtifacts(SDKRequest& Request, const fs::path& Directory);
};
} // namespace Mod::SDKTool
