// Copyright (c) 2026 Nelaric Contributors
/** @file HostCompiler.h
 * @brief Invokes the compiler used to build the host archive.
 * @details Part of ModTool's host build tools.
 */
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
	/// Filesystem location for path used by the compiled archive.
	fs::path Path;
	/// Collection of dependencies tracked by the compiled archive.
	std::set<fs::path> Dependencies;
};

/// Invokes the compiler used to build the host archive.
class HostCompiler
{
public:
	/**
	 * @brief Compiles generated sources and verifies the resulting archive.
	 * @param Work Owned staging directory for objects, sidecars and responses.
	 * @param Started Time used to reject dependencies changed during compilation.
	 * @param Request Inputs already selected for this operation.
	 * @param LinkWitness Link witness supplied for the current operation.
	 * @return Compiled archive result for compile archive.
	 */
	static CompiledArchive CompileArchive(const Request& Request, const fs::path& Work, const std::string& LinkWitness,
	                                      fs::file_time_type Started);
};
} // namespace Mod::BuildTool
