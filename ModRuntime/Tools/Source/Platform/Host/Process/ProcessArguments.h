// Copyright (c) 2026 Nelaric Contributors
/** @file ProcessArguments.h */
#pragma once

#include <string>
#include <string_view>

namespace Mod::BuildTool
{
class ProcessArguments
{
public:
	/// Quotes one argument under the Windows C runtime parsing rules.
	static std::string QuoteMsvc(std::string_view Value);
	/// Rejects a string that cannot be passed as an unambiguous argument.
	static void RequireArgument(std::string_view Value);
};
} // namespace Mod::BuildTool
