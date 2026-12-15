// Copyright (c) 2026 Nelaric Contributors
/** @file ProcessArguments.h
 * @brief Encodes process arguments for native host launchers.
 * @details Part of ModTool's platform adapters.
 */
#pragma once

#include <string>
#include <string_view>

namespace Mod::BuildTool
{
/// Encodes process arguments for native host launchers.
class ProcessArguments
{
public:
	/** @brief Quotes one argument under the Windows C runtime parsing rules.
	 * @param Value Text supplied to the process arguments.
	 * @return Text result for quote MSVC.
	 */
	static std::string QuoteMsvc(std::string_view Value);
	/** @brief Rejects a string that cannot be passed as an unambiguous argument.
	 * @param Value Text supplied to the process arguments.
	 */
	static void RequireArgument(std::string_view Value);
};
} // namespace Mod::BuildTool
