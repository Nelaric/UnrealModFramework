// Copyright (c) 2026 Nelaric Contributors
/** @file CommandDiagnostics.h */
#pragma once

#include <exception>

namespace Mod::SDKTool
{
class CommandDiagnostics
{
public:
	/// Writes a command diagnostic and returns the failure exit status.
	static int ReportCommandError(const std::exception& Error);
};
} // namespace Mod::SDKTool
