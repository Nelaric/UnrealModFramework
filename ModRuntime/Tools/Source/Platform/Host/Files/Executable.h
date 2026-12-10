// Copyright (c) 2026 Nelaric Contributors
/** @file Executable.h */
#pragma once

#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace Mod::BuildTool
{
namespace fs = std::filesystem;

class Executable
{
public:
	/// Returns the actual executable, independently of argv or PATH lookup.
	static fs::path ExecutablePath();
	static std::string FileName(std::string_view Name);
	static bool IsModTool(const fs::path& Program);
	static std::vector<std::string> ToolArguments(const fs::path& Program, std::string_view Group,
	                                              std::vector<std::string> Arguments);
};
} // namespace Mod::BuildTool
