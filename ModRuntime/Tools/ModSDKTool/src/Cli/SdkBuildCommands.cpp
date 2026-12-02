// Copyright (c) 2026 Nelaric Contributors
#include "SdkBuildCommands.h"

#include "Common/Files/Path.h"
#include "ModSDKTool/src/Build/DevelopmentKit.h"
#include "ModSDKTool/src/Build/ReleaseKit.h"
#include "ModSDKTool/src/Build/SdkBuild.h"
#include "ModSDKTool/src/Cli/ResultOutput.h"

#include <filesystem>
#include <map>
#include <string>

namespace Mod::SdkTool
{
using Options = std::map<std::string, std::string>;

int SdkBuildCommands::RunSdkBuild(bool bPlan)
{
	return ResultOutput::ExecuteWithResult({},
	                                       [&]
	                                       {
		                                       SdkBuild Sdk(std::filesystem::current_path());
		                                       return bPlan ? Sdk.Plan() : Sdk.Build();
	                                       });
}

int SdkBuildCommands::PlanSdkCommand(const Options&)
{
	return RunSdkBuild(true);
}

int SdkBuildCommands::BuildSdkCommand(const Options&)
{
	return RunSdkBuild(false);
}

int SdkBuildCommands::BuildDevelopmentCommand(const Options& Options)
{
	return ResultOutput::ExecuteWithResult({},
	                                       [&]
	                                       {
		                                       using Mod::BuildTool::Path;
		                                       return DevelopmentKit::Build(Path::PathFromUtf8(Options.at("--project")),
		                                                                    Path::PathFromUtf8(Options.at("--engine")));
	                                       });
}

int SdkBuildCommands::BuildEditorDevelopmentCommand(const Options& Options)
{
	return ResultOutput::ExecuteWithResult(
	    {}, [&] { return DevelopmentKit::BuildFromEditor(Mod::BuildTool::Path::PathFromUtf8(Options.at("--task"))); });
}

int SdkBuildCommands::PublishReleaseCommand(const Options& Options)
{
	return ResultOutput::ExecuteWithResult(
	    {},
	    [&]
	    {
		    using Mod::BuildTool::Path;
		    return ReleaseKit::Publish(
		        Path::PathFromUtf8(Options.at("--bundle")), Path::PathFromUtf8(Options.at("--link")),
		        Path::PathFromUtf8(Options.at("--registry")), Path::PathFromUtf8(Options.at("--stage-project")),
		        Path::PathFromUtf8(Options.at("--support")), Path::PathFromUtf8(Options.at("--kit")));
	    });
}
} // namespace Mod::SdkTool
