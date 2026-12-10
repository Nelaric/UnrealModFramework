// Copyright (c) 2026 Nelaric Contributors
/** @file SDKInspectCommand.h */
#pragma once

#include <map>
#include <string>

namespace Mod::SDKTool
{
using Options = std::map<std::string, std::string>;

class SDKInspectCommand
{
public:
	/// Reports the published SDK identity using its manifest.
	static int InspectSDKCommand(const Options& Options);
};
} // namespace Mod::SDKTool
