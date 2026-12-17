// Copyright (c) 2026 Nelaric Contributors
// Reads a target generation request and publishes its host or SDK artifacts.
#include "TargetGeneration.h"

#include "Analysis/Declarations/Ast/DeclarationAnalyzer.h"
#include "Analysis/Declarations/Ast/SourceToolInvocation.h"
#include "Analysis/Declarations/Files/Path.h"
#include "Analysis/Declarations/Files/TextFile.h"
#include "Analysis/Declarations/Generation/Artifacts/ArtifactEmitter.h"
#include "Analysis/Declarations/Generation/Artifacts/LifecycleExport.h"
#include "Analysis/Declarations/Generation/BlueprintExports.h"
#include "Analysis/Declarations/Generation/GenerationFields.h"
#include "Analysis/Declarations/Generation/GenerationCache.h"
#include "Analysis/Declarations/Generation/GenerationInputReader.h"
#include "Analysis/Declarations/Generation/GenerationModel.h"
#include "Common/Process/BuildProgress.h"
#include "Execution/WorkflowPlan.h"

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <nlohmann/json.hpp>
#include <set>
#include <stdexcept>
#include <string>
#include <utility>

namespace Mod::HeaderTool
{
namespace
{
/// Resolved paths consumed by one host or SDK contract generation.
struct GenerationRequest
{
	fs::path OutputDirectory;
	fs::path MetadataOptions;
	fs::path ClangLibrary;
	fs::path LifecycleSource;
	fs::path BlueprintSnapshot;
	bool bSDKContract;
};

/// Collects every file whose contents can change the generated artifacts.
std::set<fs::path> GenerationInputs(const GenerationInput& Input, const GenerationRequest& Request,
                                   const fs::path& RequestFile)
{
	std::set<fs::path> Inputs;
	const auto Collect = [&](const fs::path& File)
	{
		std::error_code Error;
		if (!File.empty() && fs::is_regular_file(File, Error))
		{
			Inputs.insert(File);
		}
	};
	const auto CollectDirectory = [&](const fs::path& Root)
	{
		if (Root.empty() || !fs::is_directory(Root))
		{
			return;
		}
		for (auto It = fs::recursive_directory_iterator(Root);
		     It != fs::recursive_directory_iterator(); ++It)
		{
			if (It->is_directory())
			{
				std::string Name = Path::PathToUtf8(It->path().filename());
				std::ranges::transform(Name, Name.begin(),
				                       [](unsigned char Character) { return static_cast<char>(std::tolower(Character)); });
				if (Name == "binaries" || Name == "intermediate" || Name == "saved" || Name == "content" ||
				    Name == "deriveddatacache" || Name == "obj" || Name == "bin" || Name == ".git")
				{
					It.disable_recursion_pending();
				}
			}
			else if (It->is_regular_file())
			{
				Collect(It->path());
			}
		}
	};
	Collect(RequestFile);
	Collect(Input.File);
	Collect(Input.Database);
	Collect(Input.Project.File);
	Collect(Request.MetadataOptions);
	Collect(Request.ClangLibrary);
	Collect(Request.BlueprintSnapshot);
	CollectDirectory(Request.LifecycleSource);
	CollectDirectory(Input.Project.Root / "Config");
	CollectDirectory(Input.Project.Root / "Intermediate/Build" / Input.Platform / Input.Target / "Inc");
	for (const auto& Module : Input.Modules)
	{
		CollectDirectory(Module.Root);
	}
	return Inputs;
}

void BuildTargetArtifacts(GenerationInput Input, const GenerationRequest& Request)
{
	Tools::BuildProgress Progress("ModTool header", 4 + DeclarationAnalyzer::PlannedSteps(Input));
	Progress.Advance("Analyze declarations for " + Input.Target);
	const fs::path AnalysisDatabase = Input.Database;
	auto Model = DeclarationAnalyzer::Analyze(std::move(Input), Request.MetadataOptions, Request.ClangLibrary,
	                                          AnalysisDatabase, Request.bSDKContract, Progress);
	const auto HookWork = SourceToolInvocation::Prepare(Model, AnalysisDatabase, Request.ClangLibrary);
	Tools::WorkflowPlan Exports;
	auto Hooks = Exports.Add(
	    [&]
	    {
		    Progress.Advance(Request.bSDKContract ? "Validate automatic Hook definitions"
		                                          : "Prepare automatic Hook sources");
		    return HookWork ? SourceToolInvocation::Rewrite(*HookWork) : HookSourceArtifacts{};
	    });
	Exports.Add(
	    [&]
	    {
		    Progress.Advance("Collect Blueprint exports");
		    BlueprintExports::Merge(Model, Request.BlueprintSnapshot);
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
		    if (!Request.LifecycleSource.empty())
		    {
			    Inputs.Source = fs::canonical(Request.LifecycleSource);
			    Inputs.Dependencies.insert(fs::canonical(Inputs.Source / "ModExtensionABI.h"));
			    for (const auto& Name : LifecycleExport::ExportedClasses())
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
	Progress.Advance(Request.bSDKContract ? "Write the SDK contract" : "Write generated host and SDK artifacts");
	ArtifactEmitter::Emit(std::move(Model), Request.OutputDirectory);
}
} // namespace

void GenerateTargetArtifacts(const fs::path& RequestFile)
{
	const auto File = fs::canonical(RequestFile);
	const auto Document = nlohmann::json::parse(TextFile::ReadTextFile(File));
	if (!Document.is_object() || Document.value("format", "") != "UMF.ModHeaderGenerationRequest" ||
	    !Document.contains("schemaVersion") || !Document.at("schemaVersion").is_number_integer() ||
	    Document.at("schemaVersion") != 0)
	{
		throw std::runtime_error("Expected a UMF.ModHeaderGenerationRequest v0 document.");
	}
	const auto Root = File.parent_path();
	const auto ReadPath = [&](const char* Key, bool bRequired) -> fs::path
	{
		const auto Value = bRequired ? GenerationFields::Required(Document, Key) : Document.value(Key, std::string{});
		if (Value.find('\0') != std::string::npos)
		{
			throw std::runtime_error(std::string("Invalid generation request path: ") + Key);
		}
		return Value.empty() ? fs::path{} : Root / Path::PathFromUtf8(Value);
	};
	const auto Purpose = GenerationFields::Required(Document, "purpose");
	if (Purpose != "Host" && Purpose != "SdkContract")
	{
		throw std::runtime_error("Unknown MHT generation purpose.");
	}
	auto Input = GenerationInputReader::LoadGenerationInput(ReadPath("buildInput", true));
	// Keep path reads as function arguments at the decoding boundary, as in
	// the original command. This keeps error precedence on each toolchain
	// when more than one optional field is malformed.
	const auto CollectPaths = [&](fs::path OutputDirectory, fs::path MetadataOptions, fs::path ClangLibrary,
	                              fs::path LifecycleSource, fs::path BlueprintSnapshot)
	{
		return GenerationRequest{
		    .OutputDirectory = std::move(OutputDirectory),
		    .MetadataOptions = std::move(MetadataOptions),
		    .ClangLibrary = std::move(ClangLibrary),
		    .LifecycleSource = std::move(LifecycleSource),
		    .BlueprintSnapshot = std::move(BlueprintSnapshot),
		    .bSDKContract = Purpose == "SdkContract",
		};
	};
	const auto Request =
	    CollectPaths(ReadPath("outputDirectory", true), ReadPath("metadataOptions", false), ReadPath("libclang", false),
	                 ReadPath("lifecycleSource", false), ReadPath("blueprintSnapshot", false));
	GenerationCache Cache(Request.OutputDirectory / ".generation-cache.json");
	if (Cache.Matches(GenerationInputs(Input, Request, File)))
	{
		std::cout << "ModTool header: generated artifacts are up to date; skipping analysis.\n";
		return;
	}
	BuildTargetArtifacts(std::move(Input), Request);
	Cache.Save();
}
} // namespace Mod::HeaderTool
