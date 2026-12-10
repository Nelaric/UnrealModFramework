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
/// Configures a native command, its output and stop conditions.
struct ProcessRequest
{
	std::filesystem::path Executable;
	/// Arguments after the executable name, in UTF-8.
	std::vector<std::string> Arguments;
	std::filesystem::path WorkingDirectory;
	/// Explicit child environment. An absent value inherits the parent.
	std::optional<std::map<std::string, std::string>> Environment;
	/// File that receives child stdout. An empty path uses diagnostics.
	std::filesystem::path Output;
	/// Requests cancellation when this file appears.
	std::filesystem::path CancellationFile;
	/// A zero duration disables the deadline.
	std::chrono::seconds Timeout{};
	std::stop_token Stop;
	bool bHideWindow = false;
};

/// Describes how the child finished independently of its exit code.
enum class ProcessExit
{
	Exited,
	Cancelled,
	TimedOut
};

/// Exit status and completion cause reported after process cleanup.
struct ProcessResult
{
	int ExitCode;
	ProcessExit Reason;
};

/// Executes a native child and returns only after the runner has reaped it.
class IProcessRunner
{
public:
	virtual ~IProcessRunner() = default;
	virtual ProcessResult Run(const ProcessRequest& Request) const = 0;
};

/// Returns the process-wide runner for the current host.
const IProcessRunner& NativeProcessRunner();
/// Reports whether the host captured a process interruption.
bool ProcessInterrupted();
std::uint32_t CurrentProcessId();
} // namespace Mod::Platform
