// Copyright (c) 2026 Nelaric Contributors
#include "UEProjectBuild.h"

#include "Common/Files/BuildLock.h"
#include "Common/Files/File.h"
#include "Common/Files/Path.h"
#include "Common/Files/PathName.h"
#include "Common/Files/ProjectDescriptor.h"
#include "Common/Files/WatchedFiles.h"
#include "Common/Hash/Hash.h"
#include "Common/Process/UnrealHost.h"
#include "ModBuildTool/src/Build/ContextDocument.h"
#include "ModBuildTool/src/Build/Unreal/MetadataBundle.h"
#include "ModBuildTool/src/Build/Unreal/UEHookBuild.h"
#include "ModBuildTool/src/Build/Unreal/UEHostRules.h"
#include "ModBuildTool/src/Build/Unreal/UEInvocation.h"

#include <filesystem>
#include <algorithm>
#include <iostream>
#include <map>
#include <stdexcept>
#include <string>
#include <vector>

namespace Mod::BuildTool
{
namespace
{
bool IsInside(const fs::path& Child, const fs::path& Parent)
{
	const auto Relative = Child.lexically_relative(Parent);
	return !Relative.empty() && *Relative.begin() != "..";
}

void WriteChanged(const fs::path& FilePath, const std::string& Contents)
{
	if (!fs::is_regular_file(Path::FileSystemPath(FilePath)) || File::ReadFile(FilePath) != Contents)
	{
		File::WriteFileAtomically(FilePath, Contents);
	}
}

struct ProjectInputs
{
	std::map<std::string, fs::path> Files;
	std::map<fs::path, fs::path> AdditionalPlugins;
	Json Descriptor;
	Json Scope;
};

void AddTree(ProjectInputs& Inputs, const fs::path& Source, const fs::path& Destination)
{
	if (!fs::is_directory(Path::FileSystemPath(Source)))
	{
		return;
	}
	for (auto Entry = fs::recursive_directory_iterator(Path::FileSystemPath(Source));
	     Entry != fs::recursive_directory_iterator(); ++Entry)
	{
		const auto Relative = Entry->path().lexically_relative(Path::FileSystemPath(Source));
		const auto PathInProject = Destination / Relative;
		if (Entry->is_symlink())
		{
			throw std::runtime_error("Cannot isolate a symbolic link in the host project: " +
			                         Path::PathToUtf8(Entry->path()));
		}
		if (Entry->is_directory())
		{
			const auto Name = Tools::PathName::LowercaseName(Entry->path().filename());
			if (Name != u8"binaries" && Name != u8"build" && Tools::WatchedFiles::IsExcludedDirectory(Entry->path()))
			{
				Entry.disable_recursion_pending();
			}
			else if (Name == u8"build" &&
			         Tools::PathName::LowercaseName(PathInProject.parent_path().filename()) == u8"tools")
			{
				Entry.disable_recursion_pending();
			}
		}
		else if (Entry->is_regular_file())
		{
			Inputs.Files.emplace(Path::PathToUtf8(PathInProject), Entry->path());
		}
	}
}

bool IsPluginRoot(const fs::path& Directory)
{
	const auto Root = Path::FileSystemPath(Directory);
	return fs::is_directory(Root) &&
	       std::ranges::any_of(fs::directory_iterator(Root),
	                           [](const auto& Entry) {
		                           return Entry.is_regular_file() &&
		                                  Tools::PathName::LowercaseName(Entry.path().extension()) == u8".uplugin";
	                           });
}

fs::path AddExternalRoot(ProjectInputs& Inputs, const fs::path& Source)
{
	if (const auto Found = Inputs.AdditionalPlugins.find(Source); Found != Inputs.AdditionalPlugins.end())
	{
		return Found->second;
	}
	const fs::path Search = "ExternalPlugins/" + Hash::HashBytes(Path::PathToUtf8(Source)).substr(0, 12);
	// Standard UBT looks one level below a search root for a directly mounted plugin.
	const auto Destination = IsPluginRoot(Source) ? Search / Source.filename() : Search;
	AddTree(Inputs, Source, Destination);
	Inputs.AdditionalPlugins.emplace(Source, Destination);
	Inputs.Descriptor["AdditionalPluginDirectories"].push_back(Path::PathToUtf8(Search));
	return Destination;
}

ProjectInputs ReadInputs(const fs::path& Project, const fs::path& Workspace, const fs::path& SDKPlugin)
{
	ProjectInputs Inputs;
	const auto Root = Project.parent_path();
	Inputs.Descriptor = Tools::ProjectDescriptor::Read(Project);
	for (const auto Directory : {"Source", "Config", "Content", "Plugins", "Platforms", "Build"})
	{
		AddTree(Inputs, Root / Directory, Directory);
	}
	const auto Additional = Tools::ProjectDescriptor::AdditionalPluginRoots(Project, Inputs.Descriptor);
	Inputs.Descriptor.erase("AdditionalPluginDirectories");
	for (const auto& Source : Additional)
	{
		if (IsInside(Workspace, Source) || IsInside(Source, Workspace))
		{
			throw std::runtime_error("An external plugin search root overlaps the isolated host workspace.");
		}
		AddExternalRoot(Inputs, Source);
	}
	if (!SDKPlugin.empty())
	{
		const auto Name = Path::PathToUtf8(SDKPlugin.stem());
		if (fs::exists(Root / "Plugins" / SDKPlugin.stem()))
		{
			throw std::runtime_error("The generated SDK name conflicts with a project plugin: " + Name);
		}
		auto& Plugins = Inputs.Descriptor["Plugins"];
		if (Plugins.is_null())
		{
			Plugins = Json::array();
		}
		if (std::ranges::any_of(Plugins, [&](const auto& Plugin) { return Plugin.value("Name", "") == Name; }))
		{
			throw std::runtime_error("The project already declares a plugin with the generated SDK name: " + Name);
		}
		AddTree(Inputs, SDKPlugin.parent_path(), fs::path("Plugins") / SDKPlugin.stem());
		Plugins.push_back({{"Name", Name}, {"Enabled", true}});
	}
	auto ScopeFile = Project;
	ScopeFile.replace_extension(".modexport");
	if (!fs::exists(Path::FileSystemPath(ScopeFile)))
	{
		return Inputs;
	}
	Inputs.Scope = ContextDocument::ReadJson(ScopeFile);
	const auto RelocatePlugin = [&](Json& Value)
	{
		const auto Reference = Value.get<std::string>();
		if (Tools::PathName::LowercaseName(Path::PathFromUtf8(Reference).extension()) != u8".uplugin")
		{
			return;
		}
		const auto Descriptor = Path::ResolvePath(Root, Reference);
		if (IsInside(Descriptor, Root / "Plugins"))
		{
			Value = Path::PathToUtf8(Descriptor.lexically_relative(Root));
			return;
		}
		for (const auto& [Source, Destination] : Inputs.AdditionalPlugins)
		{
			if (IsInside(Descriptor, Source))
			{
				Value = Path::PathToUtf8(Destination / Descriptor.lexically_relative(Source));
				return;
			}
		}
		if (IsInside(Workspace, Descriptor.parent_path()) || IsInside(Descriptor, Workspace))
		{
			throw std::runtime_error("The explicit export plugin overlaps the isolated host workspace.");
		}
		Value = Path::PathToUtf8(AddExternalRoot(Inputs, Descriptor.parent_path()) / Descriptor.filename());
	};
	if (auto Plugins = Inputs.Scope.find("Plugins"); Plugins != Inputs.Scope.end())
	{
		for (auto& Plugin : *Plugins)
		{
			if (Plugin.is_string())
			{
				RelocatePlugin(Plugin);
			}
			else if (auto Explicit = Plugin.find("Path"); Explicit != Plugin.end())
			{
				RelocatePlugin(*Explicit);
			}
		}
	}
	return Inputs;
}

fs::path MirrorProject(const UEHookTarget& Host, const fs::path& Workspace, const fs::path& SDKPlugin)
{
	const auto StateFile = Workspace / "inputs.json";
	const Json Owner = {{"project", Path::PathToUtf8(Host.Project)}, {"engine", Path::PathToUtf8(Host.Engine)}};
	Json Previous = Json::object();
	if (fs::is_regular_file(Path::FileSystemPath(StateFile)))
	{
		const auto State = ContextDocument::ReadJson(StateFile);
		if (State.at("owner") != Owner)
		{
			throw std::runtime_error("The isolated workspace belongs to another project or engine.");
		}
		Previous = State.at("files");
	}
	else if (!fs::is_empty(Path::FileSystemPath(Workspace)))
	{
		throw std::runtime_error("The isolated host workspace must be empty on first use.");
	}
	const auto Staged = Workspace / "Host";
	const auto Inputs = ReadInputs(Host.Project, Workspace, SDKPlugin);
	Json Current = Json::object();
	for (const auto& [Name, File] : Inputs.Files)
	{
		Current[Name] = Hash::HashFile(File);
	}
	// Record ownership of incoming files before changing the mirror so interrupted copies can be retried.
	Json Pending = Previous;
	for (const auto& [Name, Digest] : Current.items())
	{
		if (!Pending.contains(Name))
		{
			Pending[Name] = "";
		}
	}
	WriteChanged(StateFile, Json{{"owner", Owner}, {"files", Pending}, {"pending", true}}.dump());
	for (const auto& [Name, Source] : Inputs.Files)
	{
		const auto Destination = Path::ResolveGeneratedPath(Staged, Name);
		if (Previous.contains(Name) && Previous.at(Name) == Current.at(Name) &&
		    fs::is_regular_file(Path::FileSystemPath(Destination)))
		{
			continue;
		}
		const auto Bytes = File::ReadFile(Source);
		if (Hash::HashBytes(Bytes) != Current.at(Name).get_ref<const std::string&>())
		{
			throw std::runtime_error("A project input changed while preparing the isolated build: " + Name);
		}
		WriteChanged(Destination, Bytes);
	}
	for (const auto& [Name, Digest] : Previous.items())
	{
		if (!Current.contains(Name))
		{
			fs::remove(Path::FileSystemPath(Path::ResolveGeneratedPath(Staged, Name)));
		}
	}
	const auto StagedProject = Staged / Host.Project.filename();
	WriteChanged(StagedProject, Inputs.Descriptor.dump(2) + '\n');
	auto StagedScope = StagedProject;
	StagedScope.replace_extension(".modexport");
	if (Inputs.Scope.is_null())
	{
		fs::remove(Path::FileSystemPath(StagedScope));
	}
	else
	{
		WriteChanged(StagedScope, Inputs.Scope.dump(2) + '\n');
	}
	WriteChanged(StateFile, Json{{"owner", Owner}, {"files", Current}, {"pending", false}}.dump());
	return StagedProject;
}

void Prepare(UEHookTarget& Editor)
{
	Editor.Mode = "bootstrap";
	Editor.Metadata = Editor.Project.parent_path() / "Intermediate/ModTools/Metadata/Local" / Editor.Target /
	                  Editor.Platform / Editor.Architecture;
	Editor.bLocalMetadata = true;
	UEHostRules::Prepare(Editor.Project);
	MetadataBundle::Prepare(Editor, MetadataBundle::EPhase::Both);
	Editor.Mode = "normal";
}
} // namespace

std::string UEProjectBuild::ChooseTarget(const Json& Types, std::string_view Type, const std::string& Preferred)
{
	if (Types.value(Preferred, "") == Type)
	{
		return Preferred;
	}
	std::vector<std::string> Candidates;
	for (const auto& [Name, TargetType] : Types.items())
	{
		if (TargetType.get_ref<const std::string&>() == Type)
		{
			Candidates.push_back(Name);
		}
	}
	if (Candidates.size() == 1)
	{
		return Candidates.front();
	}
	throw std::runtime_error("Use the UE BuildSettings default target for " + std::string(Type) +
	                         " so the project has one discoverable target. Found: " + Json(Candidates).dump());
}

void UEProjectBuild::Build(UEHookTarget Target)
{
	Target.Project = fs::canonical(Path::FileSystemPath(Target.Project));
	Target.Engine = UEInvocation::EngineDirectory(Target.Engine);
	const auto State = Target.Project.parent_path() / "Intermediate/ModTools";
	const BuildLock Lock(State / "HostProject");
	if (!UEHostRules::RequiresManagedBuild(Target.Project))
	{
		UEHookBuild::BuildWithoutExports(Target);
		return;
	}
	auto Editor = Target;
	Editor.Platform = Tools::UnrealHost::Platform;
	Editor.Architecture = Tools::UnrealHost::Architecture;
	Editor.Configuration = "Development";
	const auto Targets = MetadataBundle::QueryTargets(Editor, State / "LocalTargets.json", false);
	const auto Candidates = Targets.contains(Target.Target)
	                            ? Targets
	                            : MetadataBundle::QueryTargets(Editor, State / "LocalAllTargets.json", true);
	Editor.Target = Candidates.value(Target.Target, "") == "Editor"
	                    ? Target.Target
	                    : ChooseTarget(Targets, "Editor", Path::PathToUtf8(Target.Project.stem()) + "Editor");
	Prepare(Editor);
	Target.Mode = "normal";
	Target.Metadata = Editor.Metadata;
	Target.bLocalMetadata = true;
	UEHookBuild::Run(Target);
}

namespace
{
std::string SDKRuntimeModule(const fs::path& Plugin)
{
	const auto Descriptor = ContextDocument::ReadJson(Plugin);
	const auto Name = Descriptor.contains("UMFSharedRuntimeModule")
	                      ? ContextDocument::Text(Descriptor, "UMFSharedRuntimeModule")
	                      : Path::PathToUtf8(Plugin.stem()) + "Runtime";
	const auto& Modules = Descriptor.at("Modules");
	if (!Modules.is_array() ||
	    std::ranges::count_if(Modules, [&Name](const auto& Module)
	                          { return Module.value("Name", "") == Name && Module.value("Type", "") == "Runtime"; }) !=
	        1)
	{
		throw std::runtime_error("The SDK plugin must declare its shared Runtime module " + Name + " exactly once.");
	}
	return Name;
}
} // namespace

Json UEProjectBuild::BuildDevelopment(UEHookTarget Host, const fs::path& Location, const fs::path& SDKPlugin)
{
	Host.Project = fs::canonical(Path::FileSystemPath(Host.Project));
	Host.Engine = UEInvocation::EngineDirectory(Host.Engine);
	const auto Workspace = fs::weakly_canonical(Path::FileSystemPath(Location));
	if (IsInside(Host.Project, Workspace) || IsInside(Workspace, Host.Project.parent_path()) ||
	    IsInside(Workspace, Host.Engine) || IsInside(Host.Engine, Workspace))
	{
		throw std::runtime_error("The build workspace must be outside the original project and engine.");
	}
	const auto RuntimeModule = SDKPlugin.empty() ? std::string{} : SDKRuntimeModule(SDKPlugin);
	const BuildLock Lock(Workspace);
	fs::create_directories(Path::FileSystemPath(Workspace));
	std::cerr << "ModRuntime: Preparing isolated host workspace " << Path::PathToUtf8(Workspace) << '\n';
	Host.Project = MirrorProject(Host, Workspace, SDKPlugin);
	Host.Platform = Tools::UnrealHost::Platform;
	Host.Architecture = Tools::UnrealHost::Architecture;
	Host.Configuration = "Development";
	const auto ProjectName = Path::PathToUtf8(Host.Project.stem());
	const auto Types = MetadataBundle::QueryTargets(Host, Workspace / "targets.json", false);
	Host.Target = ChooseTarget(Types, "Editor", ProjectName + "Editor");
	const auto Game = ChooseTarget(Types, "Game", ProjectName);
	Prepare(Host);
	if (SDKPlugin.empty())
	{
		UEHookBuild::Run(Host);
	}
	const auto Editor = Host.Target;
	Host.Target = Game;
	UEHookBuild::Run(Host);
	if (!SDKPlugin.empty())
	{
		return UEHookBuild::VerifyGameRuntime(Host, RuntimeModule);
	}
	return {{"project", Path::PathToUtf8(Host.Project)},
	        {"editor", Editor},
	        {"game", Game},
	        {"platform", Host.Platform},
	        {"architecture", Host.Architecture},
	        {"configuration", Host.Configuration}};
}
} // namespace Mod::BuildTool
