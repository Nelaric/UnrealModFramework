// Copyright (c) 2026 Nelaric Contributors
#include "ToolProcess.h"

#include "Host/Files/Path.h"
#include "Host/ProcessRunner.h"

#include <chrono>
#include <stdexcept>

namespace Mod::SDKTool
{
int ToolProcess::RunTool(const fs::path& Executable, const std::vector<std::string>& Arguments,
                         const fs::path& WorkingDirectory, unsigned TimeoutSeconds, const fs::path& StandardOutput,
                         const fs::path& CancellationFile)
{
	if (!fs::is_regular_file(Executable) || !fs::is_directory(WorkingDirectory) || TimeoutSeconds == 0 ||
	    TimeoutSeconds > 86400)
	{
		throw std::runtime_error("Invalid executable, working directory, or tool timeout.");
	}
	const auto Result = Platform::NativeProcessRunner().Run({.Executable = Executable,
	                                                         .Arguments = Arguments,
	                                                         .WorkingDirectory = WorkingDirectory,
	                                                         .Output = StandardOutput,
	                                                         .CancellationFile = CancellationFile,
	                                                         .Timeout = std::chrono::seconds(TimeoutSeconds),
	                                                         .bHideWindow = true});
	if (Result.Reason == Platform::ProcessExit::Cancelled || Result.ExitCode == 130)
	{
		throw std::runtime_error("SDK build cancelled.");
	}
	if (Result.Reason == Platform::ProcessExit::TimedOut)
	{
		throw std::runtime_error("SDK tool timed out: " + BuildTool::Path::PathToUtf8(Executable));
	}
	return Result.ExitCode;
}
} // namespace Mod::SDKTool
