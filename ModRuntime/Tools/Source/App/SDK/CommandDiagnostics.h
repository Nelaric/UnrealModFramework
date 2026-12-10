// Copyright (c) 2026 Nelaric Contributors
/** @file CommandDiagnostics.h
 * @brief Reports failures from SDK command execution.
 * @details Part of ModTool's command-line interface.
 */
#pragma once

#include <exception>

namespace Mod::SDKTool
{
/// Reports failures from SDK command execution.
class CommandDiagnostics
{
public:
	/** @brief Writes a command diagnostic and returns the failure exit status.
	 * @param Error Error supplied for the current operation.
	 * @return Report command error value produced by the operation.
	 */
	static int ReportCommandError(const std::exception& Error);
};
} // namespace Mod::SDKTool
