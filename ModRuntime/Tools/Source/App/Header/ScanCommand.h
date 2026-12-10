// Copyright (c) 2026 Nelaric Contributors
/** @file ScanCommand.h
 * @brief Runs the lexical declaration scan from the command line.
 * @details Part of ModTool's command-line interface.
 */
#pragma once

#include <filesystem>

namespace Mod::HeaderTool
{
/// Coordinates the lexical declaration scan from the command line.
class ScanCommand
{
public:
	/** @brief Scans a project and writes its export-macro report as JSON to
	 * stdout.
	 * @param Project Unreal project used as the input scope for the operation.
	 * @param Snapshot Snapshot supplied for the current operation.
	 * @return Run scan value produced by the operation.
	 */
	static int RunScan(const std::filesystem::path& Project, const std::filesystem::path& Snapshot);
};
} // namespace Mod::HeaderTool
