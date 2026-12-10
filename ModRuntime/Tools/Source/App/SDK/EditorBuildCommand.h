// Copyright (c) 2026 Nelaric Contributors
/** @file EditorBuildCommand.h */
#pragma once

#include <map>
#include <string>

namespace Mod::SDKTool
{
using Options = std::map<std::string, std::string>;

class EditorBuildCommand
{
public:
	/// Builds the authoring Editor plugin from the supplied toolchain paths.
	static int BuildEditorCommand(const Options& Options);
};
} // namespace Mod::SDKTool
