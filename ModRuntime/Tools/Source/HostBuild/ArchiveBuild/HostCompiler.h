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

/// A staged archive and the compiler inputs that justify its reuse.
struct CompiledArchive
{
	fs::path Path;
	std::set<fs::path> Dependencies;
};

class HostCompiler
{
public:
	/**
	 * @brief Compiles generated sources and verifies the resulting archive.
	 * @param Work Owned staging directory for objects, sidecars and responses.
	 * @param Started Time used to reject dependencies changed during compilation.
	 */
	static CompiledArchive CompileArchive(const Request& Request, const fs::path& Work, const std::string& LinkWitness,
	                                      fs::file_time_type Started);
};
} // namespace Mod::BuildTool
