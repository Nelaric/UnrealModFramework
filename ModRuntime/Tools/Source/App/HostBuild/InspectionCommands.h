// Copyright (c) 2026 Nelaric Contributors
/** @file InspectionCommands.h
 * @brief Exposes host artifact inspection through the CLI.
 * @details Part of ModTool's command-line interface.
 */
#pragma once

#include "App/HostBuild/CommandArguments.h"

namespace Mod::BuildTool
{
/// Reports archive, extension and binary inspection results to callers.
class InspectionCommands
{
public:
	/** @brief Inspects the archive for the inspection commands.
	 * @param Command Command supplied for the current operation.
	 * @return Inspect archive value produced by the operation.
	 */
	static int InspectArchive(const CommandArguments& Command);
	/** @brief Inspects the extension for the inspection commands.
	 * @param Command Command supplied for the current operation.
	 * @return Inspect extension value produced by the operation.
	 */
	static int InspectExtension(const CommandArguments& Command);
	/** @brief Inspects the binary for the inspection commands.
	 * @param Command Command supplied for the current operation.
	 * @return Inspect binary value produced by the operation.
	 */
	static int InspectBinary(const CommandArguments& Command);
};
} // namespace Mod::BuildTool
