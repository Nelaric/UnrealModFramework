// Copyright (c) 2026 Nelaric Contributors
/** @file AnalysisArguments.h
 * @brief Builds libclang arguments from a UBT compile command.
 * @details Part of ModTool's declaration analysis.
 */
#pragma once

#include "Analysis/Declarations/Generation/GenerationInput.h"

#include <filesystem>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace Mod::HeaderTool
{
namespace fs = std::filesystem;

/// Libclang arguments and the compiler inputs used to derive them.
struct PreparedAnalysisCommand
{
	/// Collection of arguments tracked by the prepared analysis command.
	std::vector<std::string> Arguments;
	/// Collection of dependencies tracked by the prepared analysis command.
	std::set<fs::path> Dependencies;
	/// Digest of the fingerprint input.
	std::string Fingerprint;
};

/// Builds libclang arguments from a UBT compile command.
class AnalysisArguments
{
public:
	/** @brief Returns the split arguments associated with the analysis arguments.
	 * @param Text Text supplied for the current operation.
	 * @return The split arguments selected for libclang declaration analysis.
	 */
	static std::vector<std::string> SplitArguments(std::string_view Text);
	/** @brief Adapts a UBT compiler invocation without dropping the target
	 * context.
	 * @param Command Command supplied for the current operation.
	 * @param Directory Directory used to resolve the paths for this operation.
	 * @param Unit Translation unit associated with the current analysis.
	 * @param Input Generation input supplied to the analysis arguments.
	 * @return Prepared analysis command result for analysis command.
	 */
	static PreparedAnalysisCommand AnalysisCommand(const std::vector<std::string>& Command, const fs::path& Directory,
	                                               const fs::path& Unit, const GenerationInput& Input);

private:
	/** @brief Expands the responses for the analysis arguments.
	 * @param Arguments Arguments supplied to the selected tool or process.
	 * @param Directory Directory used to resolve the paths for this operation.
	 * @param Expanded Expanded supplied for the current operation.
	 * @param Stack Stack supplied for the current operation.
	 * @param Dependencies Dependencies supplied for the current operation.
	 */
	static void ExpandResponses(const std::vector<std::string>& Arguments, const fs::path& Directory,
	                            std::vector<std::string>& Expanded, std::set<fs::path>& Stack,
	                            std::set<fs::path>& Dependencies);
};
} // namespace Mod::HeaderTool
