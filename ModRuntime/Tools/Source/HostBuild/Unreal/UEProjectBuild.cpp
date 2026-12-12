// Copyright (c) 2026 Nelaric Contributors
#include "UEProjectBuild.h"

#include "Host/Files/BuildLock.h"
#include "Host/Files/File.h"
#include "Host/Files/Path.h"
#include "Common/Files/PathName.h"
#include "Common/Files/ProjectDescriptor.h"
#include "Common/Files/WatchedFiles.h"
#include "Common/Hash/Hash.h"
#include "Execution/WorkflowPlan.h"
#include "Target/GameTarget.h"
#include "Unreal/UnrealHost.h"
#include "HostBuild/ArchiveBuild/ContextDocument.h"
#include "HostBuild/Unreal/MetadataBundle.h"
#include "HostBuild/Unreal/UEHookBuild.h"
#include "HostBuild/Unreal/UEInvocation.h"

#include <filesystem>
#include <algorithm>
#include <iostream>
#include <map>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace Mod::BuildTool
{
namespace
{
bool Overlaps(const fs::path& Left, const fs::path& Right)
{
	const auto NativeLeft = Path::FileSystemPath(Left);
	const auto NativeRight = Path::FileSystemPath(Right);
	return Path::IsInside(NativeLeft, NativeRight) || Path::IsInside(NativeRight, NativeLeft);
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
	Json Descriptor;
};

bool IsPluginRoot(const fs::path& Directory)
{
	const auto Root = Path::FileSystemPath(Directory);
	return fs::is_directory(Root) &&
	       std::ranges::any_of(fs::directory_iterator(Root),
	                           [](const auto& Entry)
	                           {
		                           return Entry.is_regular_file() && !Entry.is_symlink() &&
		                                  Tools::PathName::LowercaseName(Entry.path().extension()) == u8".uplugin";
	                           });
}

void AddTree(ProjectInputs& Inputs, const fs::path& Source, const fs::path& Destination, const fs::path& Workspace = {})
{
	auto Root = Path::FileSystemPath(Source);
	if (!fs::is_directory(Root))
	{
		return;
	}
	if (!Workspace.empty())
	{
		Root = Path::FileSystemPath(fs::canonical(Root));
		if (Overlaps(Root, Workspace))
		{
			throw std::runtime_error("A plugin search root overlaps the isolated host workspace.");
		}
	}
	for (auto Entry = fs::recursive_directory_iterator(Root); Entry != fs::recursive_directory_iterator(); ++Entry)
	{
		const auto Relative = Entry->path().lexically_relative(Root);
		const auto PathInProject = Destination / Relative;
		if (Entry->is_directory())
		{
			const auto Name = Tools::PathName::LowercaseName(Entry->path().filename());
			const bool bTools = Tools::PathName::LowercaseName(PathInProject.parent_path().filename()) == u8"tools";
			if ((Name != u8"binaries" && Name != u8"build" &&
			     Tools::WatchedFiles::IsExcludedDirectory(Entry->path())) ||
			    (bTools && (Name == u8"build" || Name == u8".tool")))
			{
				Entry.disable_recursion_pending();
				continue;
			}
			if (Path::IsDirectoryLink(Entry->path()))
			{
				Entry.disable_recursion_pending();
				// Resolve a linked plugin as an independent root and copy it into the mirror.
				// Refuse links that could re-enter the workspace.
				const auto Plugin = fs::canonical(Entry->path());
				if (Workspace.empty() || Overlaps(Plugin, Workspace) || !IsPluginRoot(Plugin))
				{
					throw std::runtime_error("Cannot isolate the linked project directory: " +
					                         Path::PathToUtf8(Entry->path()));
				}
				AddTree(Inputs, Plugin, PathInProject);
			}
		}
		else if (Entry->is_symlink())
		{
			throw std::runtime_error("Cannot isolate a symbolic link in the host project: " +
			                         Path::PathToUtf8(Entry->path()));
		}
		else if (Entry->is_regular_file())
		{
			Inputs.Files.emplace(Path::PathToUtf8(PathInProject), Entry->path());
		}
	}
}

void AddExternalRoot(ProjectInputs& Inputs, const fs::path& Source, const fs::path& Workspace)
{
	const fs::path Search = "ExternalPlugins/" + Hash::HashBytes(Path::PathToUtf8(Source)).substr(0, 12);
	// Standard UBT looks one level below a search root for a directly mounted plugin.
	const auto Destination = IsPluginRoot(Source) ? Search / Source.filename() : Search;
	AddTree(Inputs, Source, Destination, Workspace);
	Inputs.Descriptor["AdditionalPluginDirectories"].push_back(Path::PathToUtf8(Search));
}

ProjectInputs ReadInputs(const fs::path& Project, const fs::path& Workspace, const fs::path& SDKPlugin)
{
	ProjectInputs Inputs;
	const auto Root = Project.parent_path();
	Inputs.Descriptor = Tools::ProjectDescriptor::Read(Project);
	for (const auto Directory : {"Source", "Config", "Content", "Platforms", "Build"})
	{
		AddTree(Inputs, Root / Directory, Directory);
	}
	AddTree(Inputs, Root / "Plugins", "Plugins", Workspace);
	const auto Additional = Tools::ProjectDescriptor::AdditionalPluginRoots(Project, Inputs.Descriptor);
	Inputs.Descriptor.erase("AdditionalPluginDirectories");
	for (const auto& Source : Additional)
	{
		AddExternalRoot(Inputs, Source, Workspace);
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
	std::vector<decltype(Inputs.Files)::const_iterator> Files;
	for (auto Entry = Inputs.Files.begin(); Entry != Inputs.Files.end(); ++Entry)
	{
		Files.push_back(Entry);
	}
	const auto Digests = Tools::CollectTasks(Files.size(), Tools::TaskResource::CPU,
	                                         [&](std::size_t Index) { return Hash::HashFile(Files[Index]->second); });
	Json Current = Json::object();
	for (std::size_t Index = 0; Index < Files.size(); ++Index)
	{
		Current[Files[Index]->first] = Digests[Index];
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
	const auto& PreviousFiles = std::as_const(Previous);
	Tools::CollectTasks(
	    Files.size(), Tools::TaskResource::CPU,
	    [&](std::size_t Index)
	    {
		    const auto& [Name, Source] = *Files[Index];
		    const auto Destination = Path::ResolveGeneratedPath(Staged, Name);
		    if (PreviousFiles.contains(Name) && PreviousFiles.at(Name) == Digests[Index] &&
		        fs::is_regular_file(Path::FileSystemPath(Destination)) && Hash::HashFile(Destination) == Digests[Index])
		    {
			    return false;
		    }
		    const auto Bytes = File::ReadFile(Source);
		    if (Hash::HashBytes(Bytes) != Digests[Index])
		    {
			    throw std::runtime_error("A project input changed while preparing the isolated build: " + Name);
		    }
		    WriteChanged(Destination, Bytes);
		    return true;
	    });
	for (const auto& [Name, Digest] : Previous.items())
	{
		if (!Current.contains(Name))
		{
			fs::remove(Path::FileSystemPath(Path::ResolveGeneratedPath(Staged, Name)));
		}
	}
	const auto StagedProject = Staged / Host.Project.filename();
	WriteChanged(StagedProject, Inputs.Descriptor.dump(2) + '\n');
	WriteChanged(StateFile, Json{{"owner", Owner}, {"files", Current}, {"pending", false}}.dump());
	return StagedProject;
}

void Prepare(UEHookTarget& Editor)
{
	Editor.Mode = "bootstrap";
	Editor.Metadata = Editor.Project.parent_path() / "Intermediate/ModTools/Metadata/Local" / Editor.Target /
	                  Editor.Platform / Editor.Architecture;
	Editor.bLocalMetadata = true;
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
	if (!UEHookBuild::UsesModRuntime(Target))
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
	if (Overlaps(Host.Project.parent_path(), Workspace) || Overlaps(Host.Engine, Workspace))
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
	Host.Architecture = Tools::GameTarget::DesktopArchitecture(Host.Platform);
	UEHookBuild::Run(Host);
	if (!SDKPlugin.empty())
	{
		return UEHookBuild::VerifyGameRuntime(Host, RuntimeModule);
	}
	return {{"project", Path::PathToUtf8(Host.Project)},
	        {"editor", Editor},
	        {"game", Game},
	        {"platform", Host.Platform},
	        {"architecture", Tools::UnrealHost::Architecture},
	        {"configuration", Host.Configuration}};
}
} // namespace Mod::BuildTool
