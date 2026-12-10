// Copyright (c) 2026 Nelaric Contributors
#include "SDKBuildCommands.h"

#include "Host/Files/Path.h"
#include "Workflows/DevelopmentSDK.h"
#include "SDK/Packaging/ReleaseSDK.h"
#include "SDK/Packaging/SDKBuild.h"
#include "App/SDK/ResultOutput.h"

#include <filesystem>
#include <map>
#include <string>

namespace Mod::SDKTool
{
using Options = std::map<std::string, std::string>;

int SDKBuildCommands::RunSDKBuild(bool bPlan)
{
	return ResultOutput::ExecuteWithResult({},
	                                       [&]
	                                       {
		                                       const auto Directory = std::filesystem::current_path();
		                                       return bPlan ? SDKBuild(Directory).Plan()
		                                                    : DevelopmentSDK::BuildExisting(Directory);
	                                       });
}

int SDKBuildCommands::PlanSDKCommand(const Options&)
{
	return RunSDKBuild(true);
}

int SDKBuildCommands::BuildSDKCommand(const Options&)
{
	return RunSDKBuild(false);
}

int SDKBuildCommands::BuildDevelopmentCommand(const Options& Options)
{
	return ResultOutput::ExecuteWithResult({},
	                                       [&]
	                                       {
		                                       using Mod::BuildTool::Path;
		                                       return DevelopmentSDK::Build(Path::PathFromUtf8(Options.at("--project")),
		                                                                    Path::PathFromUtf8(Options.at("--engine")));
	                                       });
}

int SDKBuildCommands::BuildAuthorCommand(const Options& Options)
{
	return ResultOutput::ExecuteWithResult({},
	                                       [&]
	                                       {
		                                       using Mod::BuildTool::Path;
		                                       return DevelopmentSDK::BuildAuthor(
		                                           Path::PathFromUtf8(Options.at("--project")),
		                                           Path::PathFromUtf8(Options.at("--engine")));
	                                       });
}

int SDKBuildCommands::BuildEditorDevelopmentCommand(const Options& Options)
{
	return ResultOutput::ExecuteWithResult(
	    {}, [&] { return DevelopmentSDK::BuildFromEditor(Mod::BuildTool::Path::PathFromUtf8(Options.at("--task"))); });
}

int SDKBuildCommands::PublishReleaseCommand(const Options& Options)
{
	return ResultOutput::ExecuteWithResult(
	    {},
	    [&]
	    {
		    using Mod::BuildTool::Path;
		    return ReleaseSDK::Publish(
		        Path::PathFromUtf8(Options.at("--bundle")), Path::PathFromUtf8(Options.at("--link")),
		        Path::PathFromUtf8(Options.at("--registry")), Path::PathFromUtf8(Options.at("--stage-project")),
		        Path::PathFromUtf8(Options.at("--support")), Path::PathFromUtf8(Options.at("--sdk")));
	    });
}
} // namespace Mod::SDKTool
