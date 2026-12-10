// Copyright (c) 2026 Nelaric Contributors
/** @file CompilerDependencies.h */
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

class CompilerDependencies
{
public:
	/// Resolves a sidecar's paths relative to the compiler working directory.
	static std::vector<fs::path> ReadCompilerDependencies(const Request& Request, const fs::path& Path);
	/// Reads an existing compiler dependency sidecar in its working directory.
	static std::vector<fs::path> ReadDependencyFile(const fs::path& Path, std::string_view Format,
	                                                const fs::path& WorkingDirectory);
	/// Fingerprints the resolved include files for reuse of the archive.
	static std::map<fs::path, std::string> HashCompilerDependencies(const std::set<fs::path>& CompilerDependencies,
	                                                                fs::file_time_type Started);
};
} // namespace Mod::BuildTool
