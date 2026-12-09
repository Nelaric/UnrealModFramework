// Copyright (c) 2026 Nelaric Contributors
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
struct ProcessRequest
{
	std::filesystem::path Executable;
	std::vector<std::string> Arguments;
	std::filesystem::path WorkingDirectory;
	std::optional<std::map<std::string, std::string>> Environment;
	std::filesystem::path Output;
	std::filesystem::path CancellationFile;
	std::chrono::seconds Timeout{};
	std::stop_token Stop;
	bool bHideWindow = false;
};

enum class ProcessExit
{
	Exited,
	Cancelled,
	TimedOut
};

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

const IProcessRunner& NativeProcessRunner();
bool ProcessInterrupted();
std::uint32_t CurrentProcessId();
} // namespace Mod::Platform
