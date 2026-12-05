// Copyright (c) 2026 Nelaric Contributors
#include "DevelopmentKit.h"

#include "Common/Files/BuildLock.h"
#include "Common/Files/EditorSdkPaths.h"
#include "Common/Files/File.h"
#include "Common/Files/Path.h"
#include "Common/Hash/Hash.h"
#include "ModSDKTool/src/Build/BuildProgress.h"
#include "ModSDKTool/src/Build/SdkBuild.h"
#include "ModSDKTool/src/Build/SdkProject.h"
#include "ModSDKTool/src/Build/Workspace.h"
#include "ModSDKTool/src/Manifest/ContractSchema.h"
#include "ModSDKTool/src/Manifest/JsonDocument.h"
#include "ModSDKTool/src/Process/ToolProcess.h"

#include <stdexcept>
#include <string>
#include <vector>

namespace Mod::SdkTool
{
using namespace Mod::BuildTool;

Json DevelopmentKit::Build(const fs::path& Project, const fs::path& Engine)
{
	const auto Host = fs::canonical(Path::FileSystemPath(Project));
	const auto Installation = fs::canonical(Path::FileSystemPath(Engine));
	if (Host.extension() != ".uproject" || !fs::is_regular_file(Path::FileSystemPath(Host)))
	{
		throw std::runtime_error("Choose the project's .uproject file for the development kit.");
	}
	const auto Publish = Tools::EditorSdkPaths::OutputDirectory(Host);
	const auto StateRoot = Tools::EditorSdkPaths::StateDirectory(Host);
	const BuildLock ProjectTask(StateRoot / ".interactive");
	const BuildLock Lock(StateRoot / ".build");
	const auto Mbt = SdkProject::FindBuildTool(Host);
	const auto Local =
	    fs::temp_directory_path() /
	    ("umf-" + Hash::HashBytes(Path::PathToUtf8(Host) + '\n' + Path::PathToUtf8(Installation)).substr(0, 12));
	const Workspace Results(fs::temp_directory_path());
	const auto Run = [&](const auto& Arguments, const fs::path& Output)
	{
		if (ToolProcess::RunTool(Mbt, Arguments, Host.parent_path(), 3 * 60 * 60, Output) != 0)
		{
			throw std::runtime_error(
			    "ModBuildTool failed. See the preceding diagnostic and the isolated build logs at " +
			    Path::PathToUtf8(Local) + ".");
		}
		return JsonDocument::ReadJson(Output);
	};
	BuildProgress::ReportStage("BuildHost", "Discovering and building the native Development Editor and Game.");
	const auto Profiles =
	    Run(std::vector<std::string>{"build-development-host", "--engine", Path::PathToUtf8(Installation), "--project",
	                                 Path::PathToUtf8(Host), "--workspace", Path::PathToUtf8(Local / "p")},
	        Results.Root / "host.json");
	const auto Producer = Path::PathFromUtf8(JsonDocument::Text(Profiles, "project"));
	SdkBuild Sdk(Producer.parent_path(), Publish, Profiles, SdkPublication::Versioned);
	Json Game;
	auto Result = Sdk.Build(
	    [&](const fs::path& Plugin, const Json& Contract)
	    {
		    BuildProgress::ReportStage("BuildGameRuntime", "Installing the generated SDK Runtime in an isolated Game.");
		    Game =
		        Run(std::vector<std::string>{"verify-development-runtime", "--engine", Path::PathToUtf8(Installation),
		                                     "--project", Path::PathToUtf8(Producer), "--workspace",
		                                     Path::PathToUtf8(Local / "r"), "--sdk-plugin", Path::PathToUtf8(Plugin)},
		            Results.Root / "runtime.json");
		    const auto& Link = Game.at("link");
		    for (const auto* Field : {"contractHash", "projectionHash", "nativeABIHash"})
		    {
			    if (Link.at(Field) != Contract.at(ContractSchema::ContractIdentityKey(Contract, Field)))
			    {
				    throw std::runtime_error("The installed SDK Runtime was built against a different " +
				                             std::string(Field) + ".");
			    }
		    }
		    return Game;
	    });
	Result["workspace"] = Path::PathToUtf8(Local);
	Result["gameProject"] = Game.at("project");
	Result["gameLinkReceipt"] = Game.at("linkReceipt");
	File::WriteFileAtomically(StateRoot / "Result.json", Result.dump(2) + '\n');
	return Result;
}

Json DevelopmentKit::BuildFromEditor(const fs::path& TaskFile)
{
	const BuildLock Claim(TaskFile.parent_path() / "SdkBuild");
	const auto State = JsonDocument::ReadJson(TaskFile);
	JsonDocument::RequireFormat(State, "UMF.EditorSdkTask", {1});
	if (State.at("stage") != "BuildingSDK")
	{
		throw std::runtime_error("The Editor task is not awaiting an SDK build.");
	}
	const auto Started = TaskFile.parent_path() / "SdkStarted";
	if (fs::exists(Started))
	{
		throw std::runtime_error("The SDK part of this Editor task has already started.");
	}
	File::WriteFileAtomically(Started, "");
	ToolProcess::SetCancellationFile(TaskFile.parent_path() / "Cancel");
	const auto Project = fs::canonical(Path::PathFromUtf8(JsonDocument::Text(State, "project")));
	const auto StateRoot = Tools::EditorSdkPaths::StateDirectory(Project);
	const auto Mbt = SdkProject::FindBuildTool(Project);
	const auto Verify = [&]
	{
		if (ToolProcess::RunTool(Mbt, {"validate-editor-sdk-inputs", "--task", Path::PathToUtf8(TaskFile)},
		                         Project.parent_path(), 600, {}) != 0)
		{
			throw std::runtime_error("The saved Editor SDK inputs changed or the task was cancelled.");
		}
	};
	const BuildLock Lock(StateRoot / ".build");
	Verify();
	SdkBuild Sdk(Project, {}, State.at("sdkProfile"), SdkPublication::Current);
	auto Result = Sdk.Build({}, Verify);
	Result["taskId"] = State.at("taskId");
	File::WriteFileAtomically(StateRoot / "Result.json", Result.dump(2) + '\n');
	return Result;
}
} // namespace Mod::SdkTool
