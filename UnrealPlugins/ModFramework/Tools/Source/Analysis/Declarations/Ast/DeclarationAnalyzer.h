// Copyright (c) 2026 Nelaric Contributors
/** @file DeclarationAnalyzer.h
 * @brief Analyzes selected UBT units and resolves export bindings.
 * @details Part of ModTool's declaration analysis.
 */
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
	/** @brief Returns the planned steps associated with the declaration analyzer.
	 * @param Input Generation input supplied to the declaration analyzer.
	 * @return Planned steps value produced by the operation.
	 */
	static std::size_t PlannedSteps(const GenerationInput& Input);
	/**
	 * @brief Parses translation units concurrently and binds them in input order.
	 * @param AnalysisDatabase The UBT compile database for this target variant.
	 * @param Progress Reports analysis steps from executor workers.
	 * @return The resolved declarations and dependencies used for artifact
	 * generation.
	 * @param Input Generation input supplied to the declaration analyzer.
	 * @param Options Options controlling the current operation.
	 * @param ClangLibrary Clang library supplied for the current operation.
	 * @param bSDKContract Whether to apply the SDK contract behavior.
	 */
	static GenerationModel Analyze(GenerationInput Input, const fs::path& Options, const fs::path& ClangLibrary,
	                               const fs::path& AnalysisDatabase, bool bSDKContract, Tools::BuildProgress& Progress);
};
} // namespace Mod::HeaderTool
