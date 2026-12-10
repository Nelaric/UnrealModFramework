// Copyright (c) 2026 Nelaric Contributors
/** @file Process.h
 * @brief Launches and observes a native child process.
 * @details Part of ModTool's platform adapters.
 */
#pragma once

#include <filesystem>
#include <map>
#include <string>
#include <vector>

namespace Mod::BuildTool
{
namespace fs = std::filesystem;

/// Launches and observes a native child process.
class Process
{
public:
	/** @brief Runs an argument vector and optionally captures stdout in a fresh
	 * file.
	 * @param Executable Executable supplied for the current operation.
	 * @param Arguments Arguments supplied to the selected tool or process.
	 * @param WorkingDirectory Directory from which relative process paths are
	 * resolved.
	 * @param Environment Environment supplied for the current operation.
	 * @param StandardOutput Standard output supplied for the current operation.
	 * @return Run process value produced by the operation.
	 */
	static int RunProcess(const fs::path& Executable, const std::vector<std::string>& Arguments,
	                      const fs::path& WorkingDirectory, const std::map<std::string, std::string>& Environment,
	                      const fs::path& StandardOutput = {});
};
} // namespace Mod::BuildTool
