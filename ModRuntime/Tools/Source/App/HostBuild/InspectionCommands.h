// Copyright (c) 2026 Nelaric Contributors
/** @file InspectionCommands.h */
#pragma once

#include "App/HostBuild/CommandArguments.h"

namespace Mod::BuildTool
{
/// Reports archive, extension and binary inspection results to callers.
class InspectionCommands
{
public:
	static int InspectArchive(const CommandArguments& Command);
	static int InspectExtension(const CommandArguments& Command);
	static int InspectBinary(const CommandArguments& Command);
};
} // namespace Mod::BuildTool
