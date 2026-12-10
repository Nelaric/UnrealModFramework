// Copyright (c) 2026 Nelaric Contributors
/** @file CompilerDependencies.h
 * @brief Reads compiler dependency information for host build inputs.
 * @details Part of ModTool's host build tools.
 */
#pragma once

#include "HostBuild/ArchiveBuild/Request.h"

#include <filesystem>
#include <map>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace Mod::BuildTool
{
namespace fs = std::filesystem;

/// Loads compiler dependency information for host build inputs.
class CompilerDependencies
{
public:
	/** @brief Resolves a sidecar's paths relative to the compiler working
	 * directory.
	 * @param Request Inputs already selected for this operation.
	 * @param Path Filesystem path supplied as path for the compiler dependencies.
	 * @return The compiler dependencies selected for native host archive
	 * verification.
	 */
	static std::vector<fs::path> ReadCompilerDependencies(const Request& Request, const fs::path& Path);
	/** @brief Reads an existing compiler dependency sidecar in its working
	 * directory.
	 * @param Path Filesystem path supplied as path for the compiler dependencies.
	 * @param Format Format supplied for the current operation.
	 * @param WorkingDirectory Directory from which relative process paths are
	 * resolved.
	 * @return The dependency file selected for native host archive verification.
	 */
	static std::vector<fs::path> ReadDependencyFile(const fs::path& Path, std::string_view Format,
	                                                const fs::path& WorkingDirectory);
	/** @brief Fingerprints the resolved include files for reuse of the archive.
	 * @param CompilerDependencies Compiler dependencies supplied for the current
	 * operation.
	 * @param Started Started supplied for the current operation.
	 * @return Path to the hash compiler dependencies.
	 */
	static std::map<fs::path, std::string> HashCompilerDependencies(const std::set<fs::path>& CompilerDependencies,
	                                                                fs::file_time_type Started);
};
} // namespace Mod::BuildTool
