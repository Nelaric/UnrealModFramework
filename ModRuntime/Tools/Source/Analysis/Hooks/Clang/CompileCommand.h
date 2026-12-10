// Copyright (c) 2026 Nelaric Contributors
/** @file CompileCommand.h
 * @brief Represents one source compilation action for Hook rewriting.
 * @details Part of ModTool's Hook analysis.
 */
#pragma once

#include <string>
#include <vector>

namespace Mod::SourceTool
{
/// Stores the working directory and full libclang argument vector.
struct CompileCommand
{
	/// Collection of arguments tracked by the compile command.
	std::vector<std::string> Arguments;
};
} // namespace Mod::SourceTool
