// Copyright (c) 2026 Nelaric Contributors
/** @file SDKBuildCommands.h */
#pragma once

#include <map>
#include <string>

namespace Mod::SDKTool
{
using Options = std::map<std::string, std::string>;

/// Dispatches SDK workflows and writes machine-readable results.
class SDKBuildCommands
{
public:
	static int PlanSDKCommand(const Options& Options);
	static int BuildSDKCommand(const Options& Options);
	static int BuildEditorDevelopmentCommand(const Options& Options);
	static int BuildDevelopmentCommand(const Options& Options);
	static int BuildAuthorCommand(const Options& Options);
	static int PublishReleaseCommand(const Options& Options);

private:
	static int RunSDKBuild(bool bPlan);
};
} // namespace Mod::SDKTool
