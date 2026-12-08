// Copyright (c) 2026 Nelaric Contributors
/** @file UECommands.h */
#pragma once

#include "ModBuildTool/src/Cli/CommandArguments.h"

namespace Mod::BuildTool
{
class UECommands
{
public:
	static int PrepareMetadata(const CommandArguments& Command);
	static int ProcessNativeBuildMetadata(const CommandArguments& Command);
	static int ValidateMetadata(const CommandArguments& Command);
	static int BuildTarget(const CommandArguments& Command);
	static int RewriteNativeCompileActions(const CommandArguments& Command);
	static int ExportUEActions(const CommandArguments& Command);
	static int ExecuteUEActions(const CommandArguments& Command);
	static int RefreshWatches(const CommandArguments& Command);
	static int FinalizeTarget(const CommandArguments& Command);
	static int EditorBuildWitness(const CommandArguments& Command);
	static int RunEditorSDKTask(const CommandArguments& Command);
	static int GuardHost(const CommandArguments& Command);
	static int StageHostSources(const CommandArguments& Command);
	static int BuildProject(const CommandArguments& Command);
	static int BuildDevelopmentHost(const CommandArguments& Command);
	static int PrepareAuthorContracts(const CommandArguments& Command);
};
} // namespace Mod::BuildTool
