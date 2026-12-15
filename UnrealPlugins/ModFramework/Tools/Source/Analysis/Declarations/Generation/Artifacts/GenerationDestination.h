// Copyright (c) 2026 Nelaric Contributors
/** @file GenerationDestination.h
 * @brief Selects the destination for a generated artifact set.
 * @details Part of ModTool's declaration analysis.
 */
#pragma once

#include "Analysis/Declarations/Generation/GenerationModel.h"

#include <filesystem>

namespace Mod::HeaderTool
{
namespace fs = std::filesystem;

/// Selects the destination for a generated artifact set.
class GenerationDestination
{
public:
	/** @brief Resolves the output directory and rejects paths containing inputs.
	 * @param Model Model supplied for the current operation.
	 * @param OutputDirectory Destination for the output directory.
	 * @return Path to the output root.
	 */
	static fs::path ResolveOutputRoot(const GenerationModel& Model, const fs::path& OutputDirectory);
};
} // namespace Mod::HeaderTool
