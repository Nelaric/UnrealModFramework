// Copyright (c) 2026 Nelaric Contributors
#include "APIGenerator.h"

#include "Common/Process/BuildProgress.h"
#include "ModHeaderTool/src/Generation/BlueprintExports.h"
#include "ModHeaderTool/src/Analysis/DeclarationAnalyzer.h"
#include "ModHeaderTool/src/Analysis/SourceErrorAnalyzer.h"
#include "ModHeaderTool/src/Analysis/SourceToolInvocation.h"
#include "ModHeaderTool/src/Generation/Artifacts/ArtifactEmitter.h"
#include "ModHeaderTool/src/Generation/Artifacts/LifecycleExport.h"
#include "ModHeaderTool/src/Generation/GenerationInputReader.h"
#include "ModHeaderTool/src/Generation/GenerationModel.h"

#include <filesystem>
#include <nlohmann/json.hpp>
#include <set>
#include <stdexcept>
#include <string>
#include <utility>

namespace Mod::HeaderTool
{
namespace fs = std::filesystem;
using Json = nlohmann::json;

APIGenerator::APIGenerator(const fs::path& BuildInput) : Input(GenerationInputReader::LoadGenerationInput(BuildInput))
{
}

void APIGenerator::Generate(const fs::path& OutputDirectory, const fs::path& Options, const fs::path& ClangLibrary,
                            const fs::path& LifecycleSource, const fs::path& BlueprintSnapshot,
                            const fs::path& SourceTool, bool bSDKContract) &&
{
	Tools::BuildProgress Progress("ModHeaderTool", 5 + DeclarationAnalyzer::PlannedSteps(Input));
	Progress.Advance("Analyze declarations for " + Input.Target);
	const fs::path AnalysisDatabase = Input.Database;
	auto Model =
	    DeclarationAnalyzer::Analyze(std::move(Input), Options, ClangLibrary, AnalysisDatabase, bSDKContract, Progress);
	Progress.Advance("Analyze source error declarations");
	SourceErrorAnalyzer::AnalyzeSourceErrors(Model, AnalysisDatabase, ClangLibrary, SourceTool);
	Progress.Advance(bSDKContract ? "Validate automatic Hook definitions" : "Prepare automatic Hook sources");
	SourceToolInvocation::RewriteHooks(Model, AnalysisDatabase, ClangLibrary, SourceTool);
	Progress.Advance("Collect Blueprint and lifecycle exports");
	BlueprintExports::Merge(Model, BlueprintSnapshot);
	if (!LifecycleSource.empty())
	{
		Model.LifecycleSource = fs::canonical(LifecycleSource);
		Model.Dependencies.insert(fs::canonical(Model.LifecycleSource / "ModExtensionABI.h"));
		for (const auto& Name : LifecycleExport::ExportedClasses(Model.LifecycleSource))
		{
			Model.Dependencies.insert(fs::canonical(Model.LifecycleSource / (Name + ".h")));
		}
	}
	Progress.Advance(bSDKContract ? "Write the SDK contract" : "Write generated host and SDK artifacts");
	ArtifactEmitter::Emit(std::move(Model), OutputDirectory);
}
} // namespace Mod::HeaderTool
