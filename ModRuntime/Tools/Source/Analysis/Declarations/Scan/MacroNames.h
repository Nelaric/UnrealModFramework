// Copyright (c) 2026 Nelaric Contributors
/** @file MacroNames.h
 * @brief Lists the export markers recognized by the scanner.
 * @details Part of ModTool's declaration analysis.
 */
#pragma once

#include <string_view>

namespace Mod::HeaderTool
{
/// Lists the export markers recognized by the scanner.
class MacroNames
{
public:
	/** @brief Recognizes the public marker spellings scanned by MHT.
	 * @param Name Name supplied for the current operation.
	 * @return True when the export macro condition holds.
	 */
	static bool IsExportMacro(std::string_view Name);
};
} // namespace Mod::HeaderTool
