// Copyright (c) 2026 Nelaric Contributors
/** @file ToolProcess.h */
#pragma once

#include <filesystem>
#include <string>
#include <vector>

namespace Mod::SDKTool
{
namespace fs = std::filesystem;

class ToolProcess
{
public:
	/** @brief Runs a tool and returns the child process exit status.
	 * @param TimeoutSeconds Runtime limit from 1 to 86400 seconds.
	 * @param StandardOutput Redirects stdout when the path is supplied.
	 * @param CancellationFile Creation of this file requests cancellation.
	 * @throws std::runtime_error on timeout or cancellation. Child exit 130
	 * is also treated as cancellation.
	 */
	static int RunTool(const fs::path& Executable, const std::vector<std::string>& Arguments,
	                   const fs::path& WorkingDirectory, unsigned TimeoutSeconds, const fs::path& StandardOutput = {},
	                   const fs::path& CancellationFile = {});
};
} // namespace Mod::SDKTool
