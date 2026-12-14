// Copyright (c) 2026 Nelaric Contributors
/** @file ArtifactEmitter.h
 * @brief Publishes the files produced by declaration generation.
 * @details Part of ModTool's declaration analysis.
 */
#pragma once

#include "Analysis/Declarations/Generation/GenerationModel.h"

#include <filesystem>

namespace Mod::HeaderTool
{
namespace fs = std::filesystem;

/// Publishes the files produced by declaration generation.
class ArtifactEmitter
{
public:
	/** @brief Publishes a rendered artifact batch and prints its manifest path.
	 * @param Model Model supplied for the current operation.
	 * @param OutputDirectory Destination for the output directory.
	 */
	static void Emit(GenerationModel Model, const fs::path& OutputDirectory);
};
} // namespace Mod::HeaderTool
