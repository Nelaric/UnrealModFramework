// Copyright (c) 2026 Nelaric Contributors
/** @file ProcessRunner.h */
#pragma once

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <map>
#include <optional>
#include <stop_token>
#include <string>
#include <vector>

namespace Mod::Platform
{
/// Launch inputs for a native child whose lifetime the runner manages.
struct ProcessRequest
{
	/// Executable path supplied directly to the operating system.
	std::filesystem::path Executable;
	/// Unquoted UTF-8 arguments, excluding the executable name.
	std::vector<std::string> Arguments;
	/// Working directory to apply before the executable runs.
	std::filesystem::path WorkingDirectory;
	/// Complete child environment, or absent to inherit it.
	std::optional<std::map<std::string, std::string>> Environment;
	/// New stdout file. If empty, stdout joins the tool diagnostics.
	std::filesystem::path Output;
	/// If present, this regular file requests cancellation.
	std::filesystem::path CancellationFile;
	/// Maximum wait after launch, with zero disabling the time limit.
	std::chrono::seconds Timeout{};
	/// Optional in-process stop signal.
	std::stop_token Stop;
	/// Suppresses the Windows console or attaches POSIX stdin to /dev/null.
	bool bHideWindow = false;
};

/// Why the runner finished waiting for the child.
enum class ProcessExit
{
	/// The child terminated on its own. Inspect the exit code for success.
	Exited,
	/// A stop request interrupted the child.
	Cancelled,
	/// The request deadline expired.
	TimedOut
};

/// Reaped child outcome, including synthetic stop statuses.
struct ProcessResult
{
	/// Child status, or 130 on cancellation and 124 on timeout.
	int ExitCode;
	/// Reason for the end of process supervision.
	ProcessExit Reason;
};

/// Executes a native child and returns only after the runner has reaped it.
class IProcessRunner
{
public:
	virtual ~IProcessRunner() = default;
	/** @brief Runs a child and waits for it to terminate.
	 * @param Request Launch paths, arguments, output and stop controls.
	 * @return Exit status and termination reason after the child is reaped.
	 * @details stderr remains in the tool's diagnostics stream. The caller
	 * owns interpretation of process exit codes and output files.
	 */
	virtual ProcessResult Run(const ProcessRequest& Request) const = 0;
};

/// Returns the process-wide runner for the current host.
const IProcessRunner& NativeProcessRunner();
/// Reports whether the host captured a process interruption.
bool ProcessInterrupted();
std::uint32_t CurrentProcessId();
} // namespace Mod::Platform
