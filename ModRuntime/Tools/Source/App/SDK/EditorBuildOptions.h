// Copyright (c) 2026 Nelaric Contributors
/** @file EditorBuildOptions.h */
#pragma once

#include "SDK/Editor/EditorBuild.h"

#include <map>
#include <string>

namespace Mod::SDKTool
{
using Options = std::map<std::string, std::string>;

class EditorBuildOptions
{
public:
	/// Converts validated arguments into an authoring Editor build request.
	static EditorBuild ReadEditorBuild(const Options& Options);
};
} // namespace Mod::SDKTool
