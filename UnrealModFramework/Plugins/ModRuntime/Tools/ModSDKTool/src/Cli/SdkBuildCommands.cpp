// Copyright (c) 2026 Nelaric Contributors
#include "SdkBuildCommands.h"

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
} // namespace Mod::SdkTool
