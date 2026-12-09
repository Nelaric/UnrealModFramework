// Copyright (c) 2026 Nelaric Contributors
#include "APIGenerator.h"

#include "Common/Process/BuildProgress.h"
#include "Execution/WorkflowPlan.h"
#include "Analysis/Declarations/Generation/BlueprintExports.h"
#include "Analysis/Declarations/Ast/DeclarationAnalyzer.h"
#include "Analysis/Declarations/Ast/SourceToolInvocation.h"
#include "Analysis/Declarations/Generation/Artifacts/ArtifactEmitter.h"
#include "Analysis/Declarations/Generation/Artifacts/LifecycleExport.h"
#include "Analysis/Declarations/Generation/GenerationInputReader.h"
#include "Analysis/Declarations/Generation/GenerationModel.h"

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
	Tools::BuildProgress Progress("ModHeaderTool", 4 + DeclarationAnalyzer::PlannedSteps(Input));
	Progress.Advance("Analyze declarations for " + Input.Target);
	const fs::path AnalysisDatabase = Input.Database;
	auto Model =
	    DeclarationAnalyzer::Analyze(std::move(Input), Options, ClangLibrary, AnalysisDatabase, bSDKContract, Progress);
	const auto HookWork = SourceToolInvocation::Prepare(Model, AnalysisDatabase, ClangLibrary, SourceTool);
	Tools::WorkflowPlan Exports;
	auto Hooks = Exports.Add(
	    [&]
	    {
		    Progress.Advance(bSDKContract ? "Validate automatic Hook definitions" : "Prepare automatic Hook sources");
		    return HookWork ? SourceToolInvocation::Rewrite(*HookWork) : HookSourceArtifacts{};
	    });
	Exports.Add(
	    [&]
	    {
		    Progress.Advance("Collect Blueprint exports");
		    BlueprintExports::Merge(Model, BlueprintSnapshot);
		    return true;
	    });
	struct LifecycleInputs
	{
		fs::path Source;
		std::set<fs::path> Dependencies;
	};
	auto Lifecycle = Exports.Add(
	    [&]
	    {
		    LifecycleInputs Inputs;
		    if (!LifecycleSource.empty())
		    {
			    Inputs.Source = fs::canonical(LifecycleSource);
			    Inputs.Dependencies.insert(fs::canonical(Inputs.Source / "ModExtensionABI.h"));
			    for (const auto& Name : LifecycleExport::ExportedClasses(Inputs.Source))
			    {
				    Inputs.Dependencies.insert(fs::canonical(Inputs.Source / (Name + ".h")));
			    }
		    }
		    return Inputs;
	    });
	Exports.Run();
	auto HookArtifacts = Hooks.Take();
	if (!HookArtifacts.Tool.empty())
	{
		Model.Dependencies.insert(std::move(HookArtifacts.Tool));
	}
	Model.HookSources = std::move(HookArtifacts.Files);
	auto LifecycleArtifacts = Lifecycle.Take();
	Model.LifecycleSource = std::move(LifecycleArtifacts.Source);
	Model.Dependencies.merge(LifecycleArtifacts.Dependencies);
	Progress.Advance(bSDKContract ? "Write the SDK contract" : "Write generated host and SDK artifacts");
	ArtifactEmitter::Emit(std::move(Model), OutputDirectory);
}
} // namespace Mod::HeaderTool
