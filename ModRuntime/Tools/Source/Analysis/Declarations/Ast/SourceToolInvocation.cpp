// Copyright (c) 2026 Nelaric Contributors
#include "SourceToolInvocation.h"

#include "Execution/WorkflowPlan.h"
#include "Host/Files/Executable.h"
#include "Host/Files/File.h"
#include "Host/Process/Process.h"
#include "Host/Process/ProcessEnvironment.h"
#include "Contracts/HookProtocol.h"
#include "Analysis/Declarations/Files/DiagnosticLocation.h"
#include "Analysis/Declarations/Files/Path.h"
#include "Analysis/Declarations/Ast/SourceReport.h"
#include "Analysis/Declarations/Generation/GenerationInput.h"
#include "Analysis/Declarations/Hash/Hash.h"
#include "Analysis/Declarations/Project/Project.h"
#include "Analysis/Hooks/Rewrite/HookSourceWriter.h"

#include <algorithm>
#include <chrono>
#include <iostream>
#include <set>
#include <cstddef>
#include <filesystem>
#include <map>
#include <nlohmann/json.hpp>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace Mod::HeaderTool
{
namespace fs = std::filesystem;

namespace
{
std::vector<Tools::HookSourceResult> RunExternalSourceTool(const fs::path& Tool,
                                                           const Tools::HookSourceRequest& Request,
                                                           const fs::path& Work, bool bValidateOnly)
{
	const SourceReport Report(Work);
	Mod::BuildTool::File::WriteFileAtomically(Report.Request,
	                                          Tools::HookProtocol::WriteRequest(Request).dump(2) + "\n");
	const auto Arguments = Mod::BuildTool::Executable::ToolArguments(
	    Tool, "source", {bValidateOnly ? "validate-hooks" : "rewrite-hooks", Path::PathToUtf8(Report.Request)});
	const int Exit = Mod::BuildTool::Process::RunProcess(
	    Tool, Arguments, Request.ProjectRoot, Mod::BuildTool::ProcessEnvironment::CaptureEnvironment(), Report.File);
	if (Exit != 0)
	{
		throw std::runtime_error("ModSourceTool could not validate or rewrite automatic Hooks (exit code " +
		                         std::to_string(Exit) + ").");
	}
	return Tools::HookProtocol::ReadResults(nlohmann::json::parse(Mod::BuildTool::File::ReadFile(Report.File)),
	                                        bValidateOnly);
}
} // namespace

Tools::HookSourceRequest SourceToolInvocation::SourceRequest(const GenerationModel& Model, const fs::path& Database,
                                                             const fs::path& ClangLibrary)
{
	if (ClangLibrary.empty())
	{
		throw std::runtime_error("Automatic Hooks require libclang in the generation request.");
	}
	const auto& Arguments = Model.Input.AnalysisArguments;
	std::vector<std::string> AnalysisArguments;
	constexpr std::string_view ResourceOption = "-resource-dir";
	fs::path ResourceDirectory;
	for (std::size_t I = 0; I < Arguments.size(); ++I)
	{
		const std::string_view Argument = Arguments[I];
		if (Argument == ResourceOption)
		{
			ResourceDirectory = Path::PathFromUtf8(Arguments.at(++I));
		}
		else if (Argument.starts_with("-resource-dir="))
		{
			ResourceDirectory = Path::PathFromUtf8(Argument.substr(ResourceOption.size() + 1));
		}
		else
		{
			AnalysisArguments.push_back(Arguments[I]);
		}
	}
	if (!ResourceDirectory.is_absolute())
	{
		throw std::runtime_error("Automatic Hooks require an absolute -resource-dir in analysisArguments.");
	}
	return {Database,
	        fs::canonical(ClangLibrary),
	        fs::canonical(ResourceDirectory),
	        Model.Input.Project.Root,
	        Model.Input.Target,
	        std::move(AnalysisArguments),
	        {},
	        Model.Input.bStockSourceCopies};
}

std::optional<HookSourceWork> SourceToolInvocation::Prepare(const GenerationModel& Model, const fs::path& Database,
                                                            const fs::path& ClangLibrary, const fs::path& SourceTool)
{
	std::vector<Tools::HookModuleRequest> Modules;
	for (const auto& Module : Model.Input.Modules)
	{
		std::map<std::string, std::string> Dispatchers;
		for (const auto& [Id, Entry] : Model.Extensions)
		{
			if (Entry.Module == Module.Name && !Entry.DefinitionUsr.empty())
			{
				Dispatchers[Entry.DefinitionUsr] =
				    "::Mod::Generated::" + Entry.Module + "::" +
				    (Model.Input.bStockSourceCopies ? Entry.SourceDispatcherName()
				                                    : Entry.CppHelperName() + "::Dispatch");
			}
		}
		if (Dispatchers.empty())
		{
			continue;
		}
		std::set<fs::path> Candidates;
		for (const auto& [Usr, Dispatcher] : Dispatchers)
		{
			if (const auto Methods = Model.NativeMethodUnits.find(Usr); Methods != Model.NativeMethodUnits.end())
			{
				Candidates.insert(Methods->second.begin(), Methods->second.end());
			}
			else if (const auto Headers = Model.HeaderMethodUnits.find(Usr); Headers != Model.HeaderMethodUnits.end())
			{
				Candidates.insert(Headers->second.begin(), Headers->second.end());
			}
			else
			{
				// Let MST diagnose a definition that the declaration pass could not locate.
				Candidates.insert(Module.TranslationUnits.begin(), Module.TranslationUnits.end());
				break;
			}
		}
		std::vector<std::string> Sources;
		for (const auto& Unit : Module.TranslationUnits)
		{
			if (Candidates.contains(Unit))
			{
				Sources.push_back(Path::PathToUtf8(Unit));
			}
		}
		Modules.push_back({Module.Name, Module.Root, std::move(Sources), std::move(Dispatchers)});
	}
	if (Modules.empty())
	{
		return std::nullopt;
	}
	auto Request = SourceRequest(Model, Database, ClangLibrary);
	Request.Modules = std::move(Modules);
	return HookSourceWork{std::move(Request), Model.Input.Modules,
	                      SourceTool,         Model.Input.File.parent_path(),
	                      Model.bSDKContract, Model.AllowsHeaderHookDefinitions()};
}

HookSourceArtifacts SourceToolInvocation::Rewrite(const HookSourceWork& Work)
{
	using Json = nlohmann::json;
	HookSourceArtifacts Result;
	const auto Started = std::chrono::steady_clock::now();
	std::vector<Tools::HookSourceResult> Sources;
	if (Work.ExternalTool.empty())
	{
		Result.Tool = Mod::BuildTool::Executable::ExecutablePath();
		Sources = Mod::SourceTool::HookSourceWriter::Analyze(Work.Request, Work.bValidateOnly);
	}
	else
	{
		if (!fs::is_regular_file(Work.ExternalTool))
		{
			throw std::runtime_error("Build ModSourceTool for automatic Hooks: " +
			                         DiagnosticLocation::QuoteDiagnosticPath(Work.ExternalTool));
		}
		Result.Tool = fs::canonical(Work.ExternalTool);
		Sources = RunExternalSourceTool(Result.Tool, Work.Request, Work.ScratchDirectory, Work.bValidateOnly);
	}
	const auto Seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - Started).count();
	std::cerr << "UMF timing MST Hook " << (Work.bValidateOnly ? "validation " : "rewrite ") << Seconds << " s\n";
	struct SourceCopy
	{
		std::string Path;
		std::string Code;
		Json Entry;
	};
	auto Copies = Tools::CollectTasks(
	    Sources.size(), Tools::TaskResource::CPU,
	    [&](std::size_t Index) -> std::optional<SourceCopy>
	    {
		    auto& Record = Sources[Index];
		    const auto& Owner = Record.Owner;
		    const auto Module = std::ranges::find(Work.Modules, Owner, &ModuleInput::Name);
		    const auto Source = fs::canonical(Path::PathFromUtf8(Record.Source));
		    const bool bHeader = Record.Header.value_or(false);
		    if (Module == Work.Modules.end() ||
		        (!(Work.bAllowHeaderDefinitions && bHeader) &&
		         std::ranges::find(Module->TranslationUnits, Source) == Module->TranslationUnits.end()))
		    {
			    throw std::runtime_error("The reported automatic Hook source is outside its module inputs.");
		    }
		    const auto Relative = Source.lexically_relative(Module->Root);
		    if (Relative.empty() || *Relative.begin() == "..")
		    {
			    throw std::runtime_error("Automatic Hook source is outside its owning module: " +
			                             Path::PathToUtf8(Source));
		    }
		    if (Work.bValidateOnly)
		    {
			    return std::nullopt;
		    }
		    const auto Original = Hash::HashBytes(Record.Original);
		    const auto File = "Diagnostics/HookSources/" + Owner + "/" + Path::PathToUtf8(Relative);
		    auto Code = std::move(Record.Code.value());
		    const auto Witness = "UMF_ModHook_" + Hash::HashBytes(File + '\n' + Code);
		    Code += bHeader ? "\n#define " + Witness + " 1\n" : "\nextern \"C\" void " + Witness + "() {}\n";
		    Json Entry = {{"owner", Owner},    {"source", Path::PathToUtf8(Source)},     {"sourceHash", Original},
		                  {"generated", File}, {"generatedHash", Hash::HashBytes(Code)}, {"witness", Witness}};
		    if (bHeader)
		    {
			    Entry["header"] = true;
		    }
		    return SourceCopy{File, std::move(Code), std::move(Entry)};
	    });
	if (!Work.bValidateOnly)
	{
		Json Plan = Json::array();
		for (auto& Copy : Copies)
		{
			if (!Result.Files.emplace(Copy->Path, std::move(Copy->Code)).second)
			{
				throw std::runtime_error("Duplicate automatic Hook translation unit: " + Copy->Path);
			}
			Plan.push_back(std::move(Copy->Entry));
		}
		Result.Files.emplace("Diagnostics/HookSources.json",
		                     Json{{"format", "UMF.HookSourceMap"}, {"schemaVersion", 1}, {"units", Plan}}.dump(2) +
		                         '\n');
	}
	return Result;
}
} // namespace Mod::HeaderTool
