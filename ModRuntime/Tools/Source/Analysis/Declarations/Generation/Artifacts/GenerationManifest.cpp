// Copyright (c) 2026 Nelaric Contributors
#include "GenerationManifest.h"

#include "Contracts/ArtifactProtocol.h"
#include "Common/Files/WatchedFiles.h"
#include "Execution/WorkflowPlan.h"
#include "Analysis/Declarations/Files/DiagnosticLocation.h"
#include "Analysis/Declarations/Files/Path.h"
#include "Analysis/Declarations/Files/TextFile.h"
#include "Analysis/Declarations/Generation/Artifacts/GenerationPaths.h"
#include "Analysis/Declarations/Generation/Artifacts/LifecycleExport.h"
#include "Analysis/Declarations/Generation/GenerationInput.h"
#include "Analysis/Declarations/Generation/ModuleInput.h"
#include "Analysis/Declarations/Hash/Hash.h"
#include "Analysis/Declarations/Project/Project.h"
#include "Analysis/Declarations/Project/ProjectSources.h"

#include <filesystem>
#include <map>
#include <nlohmann/json.hpp>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>

namespace Mod::HeaderTool
{
namespace fs = std::filesystem;
using Json = nlohmann::json;
using Files = std::map<std::string, std::string>;

InputIndex GenerationManifest::DescribeInputs(const GenerationModel& Model)
{
	InputIndex Index;
	const std::vector<fs::path> Files(Model.Dependencies.begin(), Model.Dependencies.end());
	const auto Hashes = Tools::CollectTasks(Files.size(), Tools::TaskResource::CPU,
	                                        [&](std::size_t Position)
	                                        {
		                                        const auto& File = Files[Position];
		                                        return fs::exists(File) ? Hash::HashFile(File) : std::string();
	                                        });
	for (std::size_t Position = 0; Position < Files.size(); ++Position)
	{
		const auto& File = Files[Position];
		const auto& Digest = Hashes[Position];
		const auto Leaf = Path::PathToUtf8(File.filename());
		const bool ContextFile = File.extension() == ".rsp" || Leaf.starts_with("Definitions.") ||
		                         Leaf.starts_with("SharedDefinitions.") || Leaf.starts_with("SharedPCH.");
		Index.Dependencies.push_back(
		    {{"path", GenerationPaths::NormalizeInput(Model.Input, Path::PathToUtf8(File))}, {"contentHash", Digest}});
		Index.Files.push_back({{"path", Path::PathToUtf8(File)},
		                       {"contentHash", Digest},
		                       {"kind", ContextFile ? "AnalysisContext" : "Semantic"}});
	}
	return Index;
}

OutputIndex GenerationManifest::DescribeOutputs(const Files& GeneratedFiles)
{
	OutputIndex Index;
	std::vector<Files::const_iterator> Entries;
	for (auto Entry = GeneratedFiles.begin(); Entry != GeneratedFiles.end(); ++Entry)
	{
		Entries.push_back(Entry);
	}
	const auto Hashes = Tools::CollectTasks(Entries.size(), Tools::TaskResource::CPU, [&](std::size_t Position)
	                                        { return Hash::HashBytes(Entries[Position]->second); });
	for (std::size_t Position = 0; Position < Entries.size(); ++Position)
	{
		const auto& Path = Entries[Position]->first;
		const bool Host = Path.starts_with("Host/");
		const bool Implementation = Path.ends_with(".cpp") && !Path.starts_with("Diagnostics/HookSources/");
		std::string Owner;
		if (Host)
		{
			Owner = Path.substr(5, Path.find('/', 5) - 5);
		}
		else if (Path.starts_with("Client/"))
		{
			Owner = Path.substr(7, Path.find('/', 7) - 7);
		}
		else if (Implementation)
		{
			Owner = Path.substr(12, Path.find(".modviews.cpp") - 12);
		}
		const auto& Digest = Hashes[Position];
		Index.Hashes += Path + ":" + Digest + "\n";
		const std::string SourceRole = Path.starts_with("Client/")        ? "ClientSource"
		                               : Path.ends_with(".modverify.cpp") ? "CompileVerification"
		                                                                  : "HostBinding";
		Index.Generated.push_back({{"path", Path},
		                           {"ownerModule", Owner.empty() ? Json(nullptr) : Json(Owner)},
		                           {"role", Implementation                           ? SourceRole
		                                    : Host                                   ? "HostHeader"
		                                    : Path == LifecycleExport::LifecyclePath ? "SdkResource"
		                                    : (Path.ends_with(".modabi.h") || Path.ends_with(".modextensionsabi.h") ||
		                                       Path == "SDK/Public/ModExtensionABI.h")
		                                        ? "SdkHeader"
		                                    : Path.starts_with("SDK/")      ? "HostHeader"
		                                    : Path.starts_with("Contract/") ? "Contract"
		                                                                    : "Diagnostic"},
		                           {"contentHash", Digest}});
		if (Implementation)
		{
			Index.CompilationUnits.push_back({{"ownerModule", Owner}, {"source", Path}, {"role", SourceRole}});
		}
	}
	return Index;
}

Json GenerationManifest::DescribeWatches(const GenerationModel& Model)
{
	Json ConfigWatches = Json::array();
	for (const auto& Root : Model.ConfigRoots)
	{
		std::set<std::string> Names;
		for (const auto& File : Tools::WatchedFiles::CollectConfigFiles(Root))
		{
			Names.insert(Path::PathToUtf8(File));
		}
		ConfigWatches.push_back({{"root", Path::PathToUtf8(Root)}, {"kind", "Config"}, {"files", Names}});
	}
	std::set<fs::path> Roots;
	for (const auto& Module : Model.Input.Modules)
	{
		Roots.insert(Module.Root);
	}
	for (const auto& Root : Roots)
	{
		Project Scoped = Model.Input.Project;
		Scoped.Directories = {Root};
		std::set<std::string> Names;
		for (const auto& File : ProjectSources::CollectSourceFiles(Scoped))
		{
			Names.insert(Path::PathToUtf8(File));
		}
		ConfigWatches.push_back({{"root", Path::PathToUtf8(Root)}, {"kind", "Source"}, {"files", Names}});
	}
	return ConfigWatches;
}

Json GenerationManifest::MakeManifest(const GenerationModel& Model, const GeneratedBatch& Batch)
{
	Tools::WorkflowPlan Plan;
	const auto InputTask = Plan.Add([&] { return DescribeInputs(Model); });
	const auto OutputTask = Plan.Add([&] { return DescribeOutputs(Batch.Files); });
	const auto WatchTask = Plan.Add([&] { return DescribeWatches(Model); });
	Plan.Run();
	const auto& Inputs = InputTask.Get();
	const auto ContextHash = Hash::HashBytes(Json{
	    {"target", Model.Input.Target},
	    {"platform", Model.Input.Platform},
	    {"configuration", Model.Input.Configuration},
	    {"architecture", Model.Input.Architecture},
	    {"commands", Model.Commands},
	    {"clang", Model.ClangVersion},
	    {"macros", Model.ContextMacros}}.dump());
	const auto InputHash = Hash::HashBytes(Inputs.Dependencies.dump() + ContextHash);
	const auto& Outputs = OutputTask.Get();
	const auto GenerationId = Hash::HashBytes(InputHash + Batch.ContractHash + GeneratorVersion + Outputs.Hashes);
	Json Manifest = {{"schemaVersion", Tools::ArtifactProtocol::GeneratedArtifacts.Version},
	                 {"generatorVersion", GeneratorVersion},
	                 {"format", Tools::ArtifactProtocol::GeneratedArtifacts.Name},
	                 {"outputLayout", "Flat"},
	                 {"backend", "UObjectAPI." + Model.Input.Platform + ".v1"},
	                 {"target", Model.Input.Target},
	                 {"platform", Model.Input.Platform},
	                 {"configuration", Model.Input.Configuration},
	                 {"architecture", Model.Input.Architecture},
	                 {"generationId", GenerationId},
	                 {"status", "Complete"},
	                 {"inputHash", InputHash},
	                 {"buildContextHash", ContextHash},
	                 {"contractHash", Batch.ContractHash},
	                 {"projectionHash", Batch.ProjectionHash},
	                 {"nativeABIHash", Batch.NativeABI.at("nativeABIHash")},
	                 {"clientABI", Batch.NativeABI},
	                 {"requiredSymbols", Batch.NativeABI.at("requiredSymbols")},
	                 {"unresolvedTypeCount", 0},
	                 {"generatedFiles", Outputs.Generated},
	                 {"compilationUnits", Outputs.CompilationUnits},
	                 {"dependencies", Inputs.Dependencies},
	                 {"inputFiles", Inputs.Files},
	                 {"watchedDirectories", WatchTask.Get()}};
	if (Model.bSDKContract)
	{
		Manifest["purpose"] = "SdkContract";
	}
	return Manifest;
}
} // namespace Mod::HeaderTool
