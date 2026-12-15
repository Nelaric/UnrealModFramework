// Copyright (c) 2026 Nelaric Contributors
/** @file MetadataOptionsReader.h
 * @brief Reads the Editor's resolved metadata option catalog.
 * @details Part of ModTool's declaration analysis.
 */
#pragma once

#include "Analysis/Declarations/Metadata/MetadataOptions.h"
#include "Analysis/Declarations/Project/Project.h"

#include <filesystem>

namespace Mod::HeaderTool
{
namespace fs = std::filesystem;

/// Loads the Editor's resolved metadata option catalog.
class MetadataOptionsReader
{
public:
	/** @brief Loads an authoritative option catalog and rejects stale config
	 * inputs.
	 * @param Project Unreal project used as the input scope for the operation.
	 * @param File Filesystem path supplied as file for the metadata options
	 * reader.
	 * @return Metadata options result for load metadata options.
	 */
	static MetadataOptions LoadMetadataOptions(const Project& Project, const fs::path& File);
};
} // namespace Mod::HeaderTool
