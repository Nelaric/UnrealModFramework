// Copyright (c) 2026 Nelaric Contributors
/** @file CompileCommand.h */
#pragma once

#include <string>
#include <vector>

namespace Mod::SourceTool
{
/// Stores the working directory and full libclang argument vector.
struct CompileCommand
{
	std::vector<std::string> Arguments;
};
} // namespace Mod::SourceTool
