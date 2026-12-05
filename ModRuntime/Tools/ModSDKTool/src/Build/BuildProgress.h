// Copyright (c) 2026 Nelaric Contributors
/** @file BuildProgress.h */
#pragma once

#include <string_view>

namespace Mod::SDKTool
{
class BuildProgress
{
public:
	/// Reports a named build status to stderr.
	static void ReportStage(std::string_view Stage, std::string_view Message);
};
} // namespace Mod::SDKTool
