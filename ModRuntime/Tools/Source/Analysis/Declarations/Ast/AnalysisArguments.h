// Copyright (c) 2026 Nelaric Contributors
/** @file AnalysisArguments.h */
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
	std::vector<std::string> Arguments;
	std::set<fs::path> Dependencies;
	std::string Fingerprint;
};

class AnalysisArguments
{
public:
	static std::vector<std::string> SplitArguments(std::string_view Text);
	/// Adapts a UBT compiler invocation without dropping the target context.
	static PreparedAnalysisCommand AnalysisCommand(const std::vector<std::string>& Command, const fs::path& Directory,
	                                               const fs::path& Unit, const GenerationInput& Input);

private:
	static void ExpandResponses(const std::vector<std::string>& Arguments, const fs::path& Directory,
	                            std::vector<std::string>& Expanded, std::set<fs::path>& Stack,
	                            std::set<fs::path>& Dependencies);
};
} // namespace Mod::HeaderTool
