// Copyright (c) 2026 Nelaric Contributors
#include "UeHostRules.h"

#include "Common/Files/BuildLock.h"
#include "Common/Files/Executable.h"
#include "Common/Files/ExportModules.h"
#include "Common/Files/File.h"
#include "Common/Files/Path.h"
#include "Common/Files/TemporaryName.h"
#include "Common/Files/WatchedFiles.h"
#include "Common/Hash/Hash.h"
#include "Common/Process/Process.h"
#include "Common/Process/ProcessEnvironment.h"
#include "ModBuildTool/src/Build/OwnedStage.h"
#include "ModBuildTool/src/Build/ContextDocument.h"

#include <algorithm>
#include <iostream>
#include <map>
#include <nlohmann/json.hpp>
#include <regex>
#include <set>
#include <stdexcept>
#include <string_view>
#include <vector>

namespace Mod::BuildTool
{
namespace fs = std::filesystem;
using Json = nlohmann::json;

namespace
{
constexpr std::string_view RuleMarker = "// UMF automatic export integration";
constexpr std::string_view Diagnostic =
    "This project uses ModRuntime host exports. The active UE build needs the ModRuntime UBT integration "
    "to generate host bindings and replace Hook compile inputs.";

bool IsManagedDriver(const fs::path& Project)
{
	const auto Environment = ProcessEnvironment::CaptureEnvironment();
	for (const auto* Name : {"UMF_MBT_ACTION_EXPORT", "UMF_UE_NATIVE_BUILD"})
	{
		if (const auto Driver = Environment.find(Name); Driver != Environment.end())
		{
			std::error_code Error;
			if (fs::equivalent(Path::FileSystemPath(Project), Path::FileSystemPath(Path::PathFromUtf8(Driver->second)),
			                   Error))
			{
				return true;
			}
		}
	}
	return false;
}

void CopySources(const fs::path& Source, const fs::path& Copy, const fs::path& Generated,
                 const std::map<fs::path, Json>& Rewrites)
{
	std::set<fs::path> Expected;
	for (const auto& Entry : fs::recursive_directory_iterator(Path::FileSystemPath(Source)))
	{
		if (!Entry.is_regular_file())
		{
			continue;
		}
		const auto Relative = Entry.path().lexically_relative(Path::FileSystemPath(Source));
		if (Path::PathToUtf8(Relative.filename()).ends_with(".Build.cs"))
		{
			continue;
		}
		const auto Destination = Path::ResolveGeneratedPath(Copy, Path::PathToUtf8(Relative));
		const auto Original = fs::canonical(Entry.path());
		auto Contents = File::ReadFile(Original);
		if (const auto Hook = Rewrites.find(Original);
		    Hook != Rewrites.end() && Hash::HashBytes(Contents) == ContextDocument::Text(Hook->second, "sourceHash"))
		{
			Contents =
			    File::ReadFile(Path::ResolveGeneratedPath(Generated, ContextDocument::Text(Hook->second, "generated")));
			if (Hash::HashBytes(Contents) != ContextDocument::Text(Hook->second, "generatedHash"))
			{
				throw std::runtime_error("ModRuntime Hook source copy changed after generation: " +
				                         Path::PathToUtf8(Original));
			}
		}
		Expected.insert(Relative);
		if (!fs::is_regular_file(Path::FileSystemPath(Destination)) || File::ReadFile(Destination) != Contents)
		{
			File::WriteFileAtomically(Destination, Contents);
		}
	}
	for (const auto& Entry : fs::recursive_directory_iterator(Path::FileSystemPath(Copy)))
	{
		const auto Relative = Entry.path().lexically_relative(Path::FileSystemPath(Copy));
		if (Entry.is_regular_file() && !Expected.contains(Relative))
		{
			fs::remove(Entry.path());
		}
	}
}

struct RuleEdit
{
	fs::path Path;
	std::string Before;
	std::string After;
};

RuleEdit PrepareRule(const fs::path& Path, const std::string& Module)
{
	RuleEdit Edit{Path, File::ReadFile(Path), {}};
	// Preserve character offsets while excluding comments and strings from constructor discovery.
	static const std::regex Trivia(
	    R"rx(//[^\r\n]*|/\*[\s\S]*?\*/|@"(?:[^"]|"")*"|"(?:[^"\\]|\\[\s\S])*"|'(?:[^'\\]|\\[\s\S])*')rx");
	std::string Code = Edit.Before;
	for (auto Match = std::sregex_iterator(Edit.Before.begin(), Edit.Before.end(), Trivia);
	     Match != std::sregex_iterator(); ++Match)
	{
		std::fill_n(Code.begin() + Match->position(), Match->length(), ' ');
	}
	static const std::regex Integrated(R"(\bExportMetadata\s*\.\s*ConfigureExportModule\s*\()");
	if (std::regex_search(Code, Integrated))
	{
		return Edit;
	}
	const std::regex Constructor(
	    "\\b" + Module +
	    R"(\s*\(\s*(?:UnrealBuildTool\s*\.\s*)?ReadOnlyTargetRules\s+([A-Za-z_]\w*)\s*\)\s*(?::\s*base\s*\(\s*\1\s*\)\s*)?\{)");
	auto Match = std::sregex_iterator(Code.begin(), Code.end(), Constructor);
	if (Match == std::sregex_iterator())
	{
		throw std::runtime_error("Cannot prepare the ModuleRules constructor in " + Path::PathToUtf8(Path) +
		                         ". Put ExportMetadata.ConfigureExportModule(this, Target) in its constructor.");
	}
	const auto Offset = static_cast<std::size_t>(Match->position() + Match->length());
	const auto Target = (*Match)[1].str();
	if (++Match != std::sregex_iterator() || Edit.Before.find(RuleMarker) != std::string::npos ||
	    (fs::status(Path).permissions() & fs::perms::owner_write) == fs::perms::none)
	{
		throw std::runtime_error("ModuleRules are ambiguous or read-only: " + Path::PathToUtf8(Path));
	}
	const std::string Newline = Edit.Before.find("\r\n") != std::string::npos ? "\r\n" : "\n";
	Edit.After = Edit.Before;
	Edit.After.insert(Offset, Newline + "\t\t" + std::string(RuleMarker) + Newline +
	                              "\t\tglobal::ExportMetadata.ConfigureExportModule(this, " + Target + ");" + Newline);
	return Edit;
}

bool HasBlueprintMarker(const fs::path& Root)
{
	if (!fs::is_directory(Path::FileSystemPath(Root)))
	{
		return false;
	}
	for (auto Entry = fs::recursive_directory_iterator(Path::FileSystemPath(Root));
	     Entry != fs::recursive_directory_iterator(); ++Entry)
	{
		if (Entry->is_directory() && Tools::WatchedFiles::IsExcludedDirectory(Entry->path()))
		{
			Entry.disable_recursion_pending();
		}
		if (!Entry->is_regular_file() || Entry->path().extension() != ".uasset")
		{
			continue;
		}
		const auto Bytes = File::ReadFile(Entry->path());
		// These saved Blueprint packages contain the declaration class name even before the tag was introduced.
		if (Bytes.find("UMFExports") != Bytes.npos || Bytes.find("ModBlueprintExports") != Bytes.npos)
		{
			return true;
		}
	}
	return false;
}
Json Discover(const fs::path& Project, const char* Command)
{
#ifdef _WIN32
	constexpr auto Name = "ModHeaderTool.exe";
#else
	constexpr auto Name = "ModHeaderTool";
#endif
	const auto Environment = ProcessEnvironment::CaptureEnvironment();
	const auto Beside = Executable::ExecutablePath().parent_path();
	fs::path Tool;
	if (const auto Configured = Environment.find("UMF_MHT_EXECUTABLE"); Configured != Environment.end())
	{
		Tool = Path::ResolvePath(Project.parent_path(), Configured->second);
	}
	else
	{
		for (const auto& Candidate : {Beside / Name, Beside.parent_path() / "ModHeaderTool" / Name})
		{
			if (fs::is_regular_file(Path::FileSystemPath(Candidate)))
			{
				Tool = fs::canonical(Path::FileSystemPath(Candidate));
				break;
			}
		}
	}
	if (Tool.empty())
	{
		const auto Plugin = Tools::ExportModules::FindProjectPlugin(Project, "ModRuntime");
		const auto Local = Plugin.parent_path() / "Tools/build/ModHeaderTool" / Name;
		if (!fs::is_regular_file(Path::FileSystemPath(Local)))
		{
			throw std::runtime_error("ModHeaderTool is missing. Install the host tools shipped with ModRuntime.");
		}
		Tool = Local;
	}
	const auto Work = Project.parent_path() / "Intermediate/ModTools";
	const auto StagePath = Work / (".mbt-stage-" + TemporaryName::UniqueSuffix());
	fs::create_directories(Path::FileSystemPath(Work));
	if (!fs::create_directory(Path::FileSystemPath(StagePath)))
	{
		throw std::runtime_error("Cannot create a module discovery stage.");
	}
	const OwnedStage Stage{StagePath, Work};
	const auto Result = StagePath / "modules.json";
	if (Process::RunProcess(Tool, {Command, Path::PathToUtf8(Project)}, Project.parent_path(), Environment, Result))
	{
		throw std::runtime_error("MHT could not discover the project's export modules.");
	}
	return Json::parse(File::ReadFile(Result));
}
} // namespace

bool UeHostRules::Prepare(const fs::path& Project)
{
	const BuildLock Lock(Project.parent_path() / "Intermediate/ModTools/HostRules");
	std::vector<RuleEdit> Edits;
	bool bHasNativeExports = false;
	for (const auto& Entry : Discover(Project, "discover-build-rules"))
	{
		if (!Entry.at("hasMarkers").get<bool>())
		{
			continue;
		}
		bHasNativeExports = true;
		const auto Name = Entry.at("name").get<std::string>();
		const auto Rules = Path::PathFromUtf8(Entry.at("sourceDirectory").get<std::string>()) / (Name + ".Build.cs");
		auto Edit = PrepareRule(Rules, Name);
		if (!Edit.After.empty())
		{
			Edits.push_back(std::move(Edit));
		}
	}
	std::size_t Updated = 0;
	try
	{
		for (const auto& Edit : Edits)
		{
			if (File::ReadFile(Edit.Path) != Edit.Before)
			{
				throw std::runtime_error("ModuleRules changed during preparation: " + Path::PathToUtf8(Edit.Path));
			}
			File::WriteFileAtomically(Edit.Path, Edit.After);
			++Updated;
			std::cerr << "ModRuntime: " << Path::PathToUtf8(Edit.Path)
			          << " added ExportMetadata.ConfigureExportModule in the constructor.\n";
		}
	}
	catch (...)
	{
		while (Updated > 0)
		{
			const auto& Edit = Edits[--Updated];
			if (File::ReadFile(Edit.Path) == Edit.After)
			{
				File::WriteFileAtomically(Edit.Path, Edit.Before);
			}
		}
		throw;
	}
	return bHasNativeExports;
}

bool UeHostRules::RequiresManagedBuild(const fs::path& Project)
{
	for (const auto& Entry : Discover(Project, "discover-build-rules"))
	{
		if (Entry.at("hasMarkers").get<bool>())
		{
			return true;
		}
	}
	const auto HostTargets = Project.parent_path() / "Intermediate/ModTools/ModHeaderTool/HostTargets";
	if (fs::is_directory(Path::FileSystemPath(HostTargets)) &&
	    std::ranges::any_of(fs::recursive_directory_iterator(Path::FileSystemPath(HostTargets)),
	                        [](const auto& Entry) { return Entry.path().filename() == "watch.json"; }))
	{
		return true;
	}
	const auto Plugins = Tools::ExportModules::Discover(Project).PluginDescriptors;
	return HasBlueprintMarker(Project.parent_path() / "Content") ||
	       std::ranges::any_of(Plugins,
	                           [](const auto& Plugin) { return HasBlueprintMarker(Plugin.parent_path() / "Content"); });
}

void UeHostRules::Guard(const fs::path& Project)
{
	if (!IsManagedDriver(Project) && RequiresManagedBuild(Project))
	{
		throw std::runtime_error(std::string(Diagnostic));
	}
}

void UeHostRules::StageSources(const fs::path& Project, std::string_view Target, std::string_view Platform,
                               std::string_view Configuration)
{
	if (IsManagedDriver(Project))
	{
		return;
	}
	for (const auto Part : {Target, Platform, Configuration})
	{
		ContextDocument::RequireSymbol(Part);
	}
	const auto ModTools = Project.parent_path() / "Intermediate/ModTools";
	const auto Variant = Path::PathFromUtf8(Target) / Path::PathFromUtf8(Platform) / Path::PathFromUtf8(Configuration);
	const auto HostTargets = ModTools / "ModHeaderTool/HostTargets" / Variant;
	if (!fs::is_directory(Path::FileSystemPath(HostTargets)))
	{
		return;
	}
	const BuildLock Lock(HostTargets / "Sources");
	const auto Modules = Discover(Project, "discover");
	for (const auto& Architecture : fs::directory_iterator(Path::FileSystemPath(HostTargets)))
	{
		const auto TargetFile = Architecture.path() / "Target.json";
		if (!fs::is_regular_file(TargetFile) ||
		    !ContextDocument::ReadJson(TargetFile).at("target").value("stockSourceCopies", false))
		{
			continue;
		}
		const auto Stamp = Architecture.path() / "source-modules.json";
		const auto Scope = Modules.dump();
		if (!fs::is_regular_file(Stamp) || File::ReadFile(Stamp) != Scope)
		{
			File::WriteFileAtomically(Stamp, Scope);
		}
		const auto Sources = ModTools / "Sources" / Variant / Architecture.path().filename();
		const auto Generated = ModTools / "ModHeaderTool/Generated" / Variant / Architecture.path().filename();
		std::map<fs::path, Json> Rewrites;
		const auto HookMap = Generated / "Diagnostics/HookSources.json";
		if (fs::is_regular_file(Path::FileSystemPath(HookMap)))
		{
			const auto Plan = ContextDocument::ReadJson(HookMap);
			ContextDocument::RequireFormat(Plan, "UMF.HookSourceMap");
			for (const auto& Unit : Plan.at("units"))
			{
				Rewrites.emplace(Path::PathFromUtf8(ContextDocument::Text(Unit, "source")), Unit);
			}
		}
		std::map<std::string, fs::path> Registered;
		if (fs::is_directory(Path::FileSystemPath(Sources)))
		{
			for (const auto& Module : fs::directory_iterator(Path::FileSystemPath(Sources)))
			{
				const auto Registration = Module.path() / "Sources.json";
				if (!fs::is_regular_file(Registration))
				{
					continue;
				}
				const auto Layout = ContextDocument::ReadJson(Registration);
				const auto Rules = Path::PathFromUtf8(ContextDocument::Text(Layout, "rules"));
				if (!fs::is_regular_file(Path::FileSystemPath(Rules)) ||
				    Hash::HashFile(Rules) != ContextDocument::Text(Layout, "rulesHash"))
				{
					continue;
				}
				Registered.emplace(Path::PathToUtf8(Module.path().filename()), Rules);
				for (const auto& Root : Layout.at("roots"))
				{
					const auto SourcePath = Path::PathFromUtf8(ContextDocument::Text(Root, "source"));
					const auto Source = fs::canonical(Path::FileSystemPath(SourcePath));
					const auto Copy = Path::PathFromUtf8(ContextDocument::Text(Root, "copy"));
					const auto Relative = Path::FileSystemPath(Copy).lexically_relative(Module.path());
					const auto Destination = Path::ResolveGeneratedPath(Module.path(), Path::PathToUtf8(Relative));
					CopySources(Source, Destination, Generated, Rewrites);
				}
			}
		}
		Json Pending = Json::object();
		for (const auto& Entry : Modules)
		{
			if (!Entry.at("hasMarkers").get<bool>())
			{
				continue;
			}
			const auto Name = ContextDocument::Text(Entry, "name");
			const auto Rules =
			    Path::PathFromUtf8(ContextDocument::Text(Entry, "sourceDirectory")) / (Name + ".Build.cs");
			std::error_code Error;
			const auto Registration = Registered.find(Name);
			if (Registration == Registered.end() ||
			    !fs::equivalent(Path::FileSystemPath(Rules), Path::FileSystemPath(Registration->second), Error))
			{
				Pending[Path::PathToUtf8(Rules)] =
				    fs::is_regular_file(Path::FileSystemPath(Rules)) ? Hash::HashFile(Rules) : std::string{};
			}
		}
		if (!Pending.empty())
		{
			// Cached pre-build scripts run before UBT validates its makefile and can recreate ModuleRules.
			// Refresh the makefile through an existing dependency and let UHT check the active registration.
			const auto Watch = Architecture.path() / ".mht-watch.stamp";
			const auto State = "ModRuntime source registration pending\n" + Pending.dump() + '\n';
			if (!fs::is_regular_file(Watch) || File::ReadFile(Watch) != State)
			{
				File::WriteFileAtomically(Watch, State);
			}
		}
	}
}
} // namespace Mod::BuildTool
