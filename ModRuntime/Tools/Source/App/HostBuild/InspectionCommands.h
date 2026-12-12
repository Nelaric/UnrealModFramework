// Copyright (c) 2026 Nelaric Contributors
/** @file InspectionCommands.h
 * @brief Exposes host artifact inspection through the CLI.
 * @details Part of ModTool's command-line interface.
 */
#pragma once

namespace Mod::Tools
{
class ParsedOptions;
}

/// Native artifact inspections exposed by ModTool's build group.
namespace Mod::BuildTool
{
/// Reports archive, extension and binary inspection results to callers.
class InspectionCommands
{
public:
	/** @brief Checks a static archive and reports the symbols and file digest as JSON.
	 * @param Arguments Validated archive path, target and required symbol options.
	 * @return The status of writing the JSON report. Business errors may throw.
	 */
	static int InspectArchive(const Tools::ParsedOptions& Arguments);
	/** @brief Checks a native Mod extension and reports its file digest as JSON.
	 * @param Arguments Validated extension path and native target options.
	 * @return The status of writing the JSON report. Business errors may throw.
	 */
	static int InspectExtension(const Tools::ParsedOptions& Arguments);
	/** @brief Checks a linked image and reports its file digest as JSON.
	 * @param Arguments Validated image path, native target and image kind options.
	 * @return The status of writing the JSON report. Business errors may throw.
	 */
	static int InspectBinary(const Tools::ParsedOptions& Arguments);
};
} // namespace Mod::BuildTool
