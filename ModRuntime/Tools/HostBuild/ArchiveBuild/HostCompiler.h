// Copyright (c) 2026 Nelaric Contributors
/** @file HostCompiler.h */
#pragma once

#include "HostBuild/ArchiveBuild/Request.h"

#include <filesystem>
#include <set>
#include <string>
#include <vector>

namespace Mod::BuildTool
{
namespace fs = std::filesystem;

struct CompiledArchive
{
	fs::path Path;
	std::set<fs::path> Dependencies;
};

class HostCompiler
{
public:
	static CompiledArchive CompileArchive(const Request& Request, const fs::path& Work, const std::string& LinkWitness,
	                                      fs::file_time_type Started);
};
} // namespace Mod::BuildTool
