// Copyright (c) 2026 Nelaric Contributors
/** @file ToolProcess.h
 * @brief Invokes a native tool as part of an SDK workflow.
 * @details Part of ModTool's SDK generation and packaging.
 */
#pragma once

#include <filesystem>
#include <string>
#include <vector>

namespace Mod::SDKTool
{
namespace fs = std::filesystem;

/// Invokes a native tool as part of an SDK workflow.
class ToolProcess
{
public:
	/** @brief Runs a tool and returns the child process exit status.
	 * @param TimeoutSeconds Runtime limit from 1 to 86400 seconds.
	 * @param StandardOutput Redirects stdout when the path is supplied.
	 * @param CancellationFile Creation of this file requests cancellation.
	 * @throws std::runtime_error on timeout or cancellation. Child exit 130
	 * is also treated as cancellation.
	 * @param Executable Executable supplied for the current operation.
	 * @param Arguments Arguments supplied to the selected tool or process.
	 * @param WorkingDirectory Directory from which relative process paths are
	 * resolved.
	 * @return Run tool value produced by the operation.
	 */
	static int RunTool(const fs::path& Executable, const std::vector<std::string>& Arguments,
	                   const fs::path& WorkingDirectory, unsigned TimeoutSeconds, const fs::path& StandardOutput = {},
	                   const fs::path& CancellationFile = {});
};
} // namespace Mod::SDKTool
