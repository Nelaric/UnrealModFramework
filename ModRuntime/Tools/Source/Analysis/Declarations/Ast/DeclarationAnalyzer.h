// Copyright (c) 2026 Nelaric Contributors
/** @file DeclarationAnalyzer.h */
#pragma once

#include "Analysis/Declarations/Generation/GenerationInput.h"
#include "Analysis/Declarations/Generation/GenerationModel.h"

#include <cstddef>
#include <filesystem>

namespace Mod::Tools
{
class BuildProgress;
}

namespace Mod::HeaderTool
{
namespace fs = std::filesystem;

/// Binds active export markers to declarations in the UBT target.
class DeclarationAnalyzer
{
public:
	static std::size_t PlannedSteps(const GenerationInput& Input);
	/**
	 * @brief Parses translation units concurrently and binds them in input order.
	 * @param AnalysisDatabase The UBT compile database for this target variant.
	 * @param Progress Reports analysis steps from executor workers.
	 * @return The resolved declarations and dependencies used for artifact
	 * generation.
	 */
	static GenerationModel Analyze(GenerationInput Input, const fs::path& Options, const fs::path& ClangLibrary,
	                               const fs::path& AnalysisDatabase, bool bSDKContract, Tools::BuildProgress& Progress);
};
} // namespace Mod::HeaderTool
