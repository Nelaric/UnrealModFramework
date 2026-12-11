// Copyright (c) 2026 Nelaric Contributors
/** @file GenerationOutput.h
 * @brief Describes the artifacts produced for a host target.
 * @details Part of ModTool's declaration analysis.
 */
#pragma once

#include <filesystem>
#include <map>
#include <string>

namespace Mod::HeaderTool
{
namespace fs = std::filesystem;

/// Describes the artifacts produced for a host target.
class GenerationOutput
{
public:
	/** @brief Publishes managed files and their manifest under .mht.lock.
	 * @param Files Relative output names and contents, including the manifest.
	 * @details An update marks the manifest Generating before replacing files
	 * and deleting stale outputs. Consumers require the complete manifest.
	 * A failed update may leave a Generating manifest for the next run.
	 * @param Root Filesystem directory supplied as root for the generation
	 * output.
	 * @param ManifestName Manifest name supplied for the current operation.
	 */
	static void PublishGeneratedFiles(const fs::path& Root, const std::map<std::string, std::string>& Files,
	                                  const std::string& ManifestName);
};
} // namespace Mod::HeaderTool
