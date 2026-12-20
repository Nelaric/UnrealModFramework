// Copyright (c) 2026 Nelaric Contributors
/** @file SDKInputs.h
 * @brief Resolves the files needed to build the selected SDK.
 * @details Part of ModTool's SDK generation and packaging.
 */
#pragma once

#include "SDK/Packaging/SDKRequest.h"

#include <filesystem>
#include <string>
#include <string_view>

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

	/** @brief Reads and validates a host's content contract.
	 * @param File Contract from the editor generation or a staged SDK.
	 * @param FileHash SHA-256 of the complete editor resource.
	 * @param Digest Portable identity shared by the target generations.
	 * @param ProjectName Name of the game that owns this SDK.
	 * @param ContractHash API identity exported by the same game.
	 * @validation Checks size, bytes, schema and host identity.
	 * @throws std::exception for missing, corrupt or mismatched contracts.
	 * @return Original UTF-8 bytes, including any trailing newline.
	 */
	static std::string ReadHostContent(const fs::path& File, std::string_view FileHash, std::string_view Digest,
	                                   std::string_view ProjectName, std::string_view ContractHash);

	/** @brief Freezes the public artifacts consumed by this build.
	 * @param Request Inputs already selected for this operation.
	 * @param Directory Directory used to resolve the paths for this operation.
	 */
	static void SnapshotArtifacts(SDKRequest& Request, const fs::path& Directory);
};
} // namespace Mod::SDKTool
