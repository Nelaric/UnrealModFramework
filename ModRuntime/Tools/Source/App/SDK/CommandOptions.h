// Copyright (c) 2026 Nelaric Contributors
/** @file CommandOptions.h */
#pragma once

#include <filesystem>
#include <map>
#include <string>

namespace Mod::SDKTool
{
namespace fs = std::filesystem;
using Options = std::map<std::string, std::string>;

class CommandOptions
{
public:
	/// Decodes a required option as a filesystem path.
	static fs::path OptionPath(const Options& Options, const char* Key);
	static fs::path ResultPath(const Options& Options);
};
} // namespace Mod::SDKTool
