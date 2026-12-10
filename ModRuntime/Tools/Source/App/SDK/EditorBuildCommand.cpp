// Copyright (c) 2026 Nelaric Contributors
#include "EditorBuildCommand.h"

#include "App/SDK/CommandOptions.h"
#include "App/SDK/EditorBuildOptions.h"
#include "SDK/Editor/EditorPlugin.h"

#include <map>
#include <string>

namespace Mod::SDKTool
{
using Options = std::map<std::string, std::string>;

int EditorBuildCommand::BuildEditorCommand(const Options& Options)
{
	const auto Editor = EditorBuildOptions::ReadEditorBuild(Options);
	EditorPlugin::BuildEditorPlugin(Editor, CommandOptions::OptionPath(Options, "--package"));
	return 0;
}
} // namespace Mod::SDKTool
