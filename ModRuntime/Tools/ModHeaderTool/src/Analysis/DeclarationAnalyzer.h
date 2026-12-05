// Copyright (c) 2026 Nelaric Contributors
/** @file DeclarationAnalyzer.h */
#pragma once

#include "ModHeaderTool/src/Generation/GenerationInput.h"
#include "ModHeaderTool/src/Generation/GenerationModel.h"

#include <cstddef>
#include <filesystem>

namespace Mod::Tools
{
class BuildProgress;
}

namespace Mod::HeaderTool
{
namespace fs = std::filesystem;

class DeclarationAnalyzer
{
public:
	static std::size_t PlannedSteps(const GenerationInput& Input);
	static GenerationModel Analyze(GenerationInput Input, const fs::path& Options, const fs::path& ClangLibrary,
	                               const fs::path& AnalysisDatabase, bool bSDKContract, Tools::BuildProgress& Progress);
};
} // namespace Mod::HeaderTool
