// Copyright (c) 2026 Nelaric Contributors
/** @file CompilerDependencies.h
 * @brief Reads compiler dependency information for host build inputs.
 * @details Part of ModTool's host build tools.
 */
#pragma once

#include <filesystem>
#include <string_view>
#include <vector>

namespace Mod::BuildTool
{
namespace fs = std::filesystem;

/// Loads compiler dependency information for host build inputs.
class CompilerDependencies
{
public:
	/** @brief Reads an existing compiler dependency sidecar in its working
	 * directory.
	 * @param Path Filesystem path supplied as path for the compiler dependencies.
	 * @param Format Format supplied for the current operation.
	 * @param WorkingDirectory Directory from which relative process paths are
	 * resolved.
	 * @return The compiler dependencies resolved against the working directory.
	 */
	static std::vector<fs::path> ReadDependencyFile(const fs::path& Path, std::string_view Format,
	                                                const fs::path& WorkingDirectory);
};
} // namespace Mod::BuildTool
