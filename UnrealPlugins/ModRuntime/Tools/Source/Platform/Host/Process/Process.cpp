// Copyright (c) 2026 Nelaric Contributors
#include "Process.h"

#include "Host/ProcessRunner.h"

namespace Mod::BuildTool
{
int Process::RunProcess(const fs::path& Executable, const std::vector<std::string>& Arguments,
                        const fs::path& WorkingDirectory, const std::map<std::string, std::string>& Environment,
                        const fs::path& StandardOutput)
{
	return Platform::NativeProcessRunner()
	    .Run({.Executable = Executable,
	          .Arguments = Arguments,
	          .WorkingDirectory = WorkingDirectory,
	          .Environment = Environment,
	          .Output = StandardOutput})
	    .ExitCode;
}
} // namespace Mod::BuildTool
