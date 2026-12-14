// Copyright (c) 2026 Nelaric Contributors
#include "Host/ProcessRunner.h"

#include "Host/Files/Path.h"
#include "Host/Process/EnvironmentBlock.h"
#include "Host/Process/Handle.h"
#include "Host/Process/ProcessArguments.h"
#include "Host/Process/ProcessOutput.h"

#include <Windows.h>

#include <array>
#include <atomic>
#include <cstddef>
#include <stdexcept>

namespace Mod::Platform
{
namespace
{
using BuildTool::EnvironmentBlock;
using BuildTool::Handle;
using BuildTool::Path;
using BuildTool::ProcessArguments;
using BuildTool::ProcessOutput;

std::atomic<bool> Interrupted{false};

BOOL WINAPI Interrupt(DWORD Event)
{
	if (Event == CTRL_C_EVENT || Event == CTRL_BREAK_EVENT)
	{
		Interrupted.store(true, std::memory_order_relaxed);
		return TRUE;
	}
	return FALSE;
}

class InheritedHandles
{
public:
	InheritedHandles(HANDLE Input, HANDLE Output, HANDLE Diagnostics)
	{
		SIZE_T Size = 0;
		InitializeProcThreadAttributeList(nullptr, 1, 0, &Size);
		Storage.resize((Size + sizeof(std::max_align_t) - 1) / sizeof(std::max_align_t));
		List = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(Storage.data());
		if (!InitializeProcThreadAttributeList(List, 1, 0, &Size))
		{
			throw std::runtime_error("Cannot prepare tool process inheritance.");
		}
		Handles = {Input, Diagnostics, Output};
		const auto Count = Diagnostics == Output ? 2u : 3u;
		if (!UpdateProcThreadAttribute(List, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, Handles.data(),
		                               Count * sizeof(HANDLE), nullptr, nullptr))
		{
			DeleteProcThreadAttributeList(List);
			throw std::runtime_error("Cannot restrict tool process inheritance.");
		}
	}

	~InheritedHandles()
	{
		DeleteProcThreadAttributeList(List);
	}

	LPPROC_THREAD_ATTRIBUTE_LIST Get() const
	{
		return List;
	}

private:
	std::vector<std::max_align_t> Storage;
	std::array<HANDLE, 3> Handles{};
	LPPROC_THREAD_ATTRIBUTE_LIST List = nullptr;
};

bool Cancelled(const ProcessRequest& Request)
{
	std::error_code Error;
	return ProcessInterrupted() || Request.Stop.stop_requested() ||
	       (!Request.CancellationFile.empty() && std::filesystem::is_regular_file(Request.CancellationFile, Error));
}

class Win32ProcessRunner final : public IProcessRunner
{
public:
	Win32ProcessRunner()
	{
		if (!SetConsoleCtrlHandler(Interrupt, TRUE))
		{
			throw std::runtime_error("Cannot register tool process cancellation.");
		}
	}

	~Win32ProcessRunner() override
	{
		SetConsoleCtrlHandler(Interrupt, FALSE);
	}

	ProcessResult Run(const ProcessRequest& Request) const override
	{
		if (Cancelled(Request))
		{
			return {130, ProcessExit::Cancelled};
		}
		const auto Executable = Path::PathToUtf8(Request.Executable);
		std::wstring Command = Path::PathFromUtf8(ProcessArguments::QuoteMsvc(Executable)).wstring();
		for (const auto& Argument : Request.Arguments)
		{
			ProcessArguments::RequireArgument(Argument);
			Command += L" " + Path::PathFromUtf8(ProcessArguments::QuoteMsvc(Argument)).wstring();
		}
		if (Command.size() >= 32767)
		{
			throw std::runtime_error("Process command line exceeds Windows limits; use a response file.");
		}
		Handle Job{CreateJobObjectW(nullptr, nullptr)};
		JOBOBJECT_EXTENDED_LIMIT_INFORMATION Limits{};
		Limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
		if (Job.Value == nullptr ||
		    !SetInformationJobObject(Job.Value, JobObjectExtendedLimitInformation, &Limits, sizeof(Limits)))
		{
			throw std::runtime_error("Cannot create a tool process job.");
		}

		SECURITY_ATTRIBUTES Security{sizeof(Security), nullptr, TRUE};
		Handle Input{CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, &Security, OPEN_EXISTING, 0,
		                         nullptr)};
		const ProcessOutput Output(Request.Output);
		Handle Diagnostics;
		if (!DuplicateHandle(GetCurrentProcess(), GetStdHandle(STD_ERROR_HANDLE), GetCurrentProcess(),
		                     &Diagnostics.Value, 0, TRUE, DUPLICATE_SAME_ACCESS))
		{
			Diagnostics.Value = CreateFileW(L"NUL", GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, &Security,
			                                OPEN_EXISTING, 0, nullptr);
		}
		if (Input.Value == INVALID_HANDLE_VALUE || Diagnostics.Value == INVALID_HANDLE_VALUE)
		{
			throw std::runtime_error("Cannot inherit tool input and diagnostics.");
		}
		// SECURITY: Restrict inherited handles to the child streams. Captured
		// stdout stays separate from the shared diagnostic stream.
		const auto Stdout = Output.GetHandle(Diagnostics.Value);
		const InheritedHandles Inherited(Input.Value, Stdout, Diagnostics.Value);
		STARTUPINFOEXW Startup{};
		Startup.StartupInfo.cb = sizeof(Startup);
		Startup.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
		Startup.StartupInfo.hStdInput = Input.Value;
		Startup.StartupInfo.hStdOutput = Stdout;
		Startup.StartupInfo.hStdError = Diagnostics.Value;
		Startup.lpAttributeList = Inherited.Get();
		PROCESS_INFORMATION Info{};
		auto Environment =
		    Request.Environment ? EnvironmentBlock::MakeEnvironment(*Request.Environment) : std::vector<wchar_t>{};
		// LIFETIME: The child starts only after its cancellation job owns
		// it, so subprocesses inherit that job from the start.
		DWORD Flags = CREATE_SUSPENDED | CREATE_UNICODE_ENVIRONMENT | EXTENDED_STARTUPINFO_PRESENT;
		if (Request.bHideWindow)
		{
			Flags |= CREATE_NO_WINDOW;
		}
		if (!CreateProcessW(Request.Executable.c_str(), Command.data(), nullptr, nullptr, TRUE, Flags,
		                    Environment.empty() ? nullptr : Environment.data(), Request.WorkingDirectory.c_str(),
		                    &Startup.StartupInfo, &Info))
		{
			throw std::runtime_error("Cannot start tool: " + Executable + " (Windows error " +
			                         std::to_string(GetLastError()) + ").");
		}
		Handle Process{Info.hProcess};
		Handle Thread{Info.hThread};
		if (!AssignProcessToJobObject(Job.Value, Process.Value))
		{
			TerminateProcess(Process.Value, 1);
			WaitForSingleObject(Process.Value, INFINITE);
			throw std::runtime_error("Cannot attach tool process to its cancellation job.");
		}
		if (ResumeThread(Thread.Value) == static_cast<DWORD>(-1))
		{
			TerminateJobObject(Job.Value, 1);
			WaitForSingleObject(Process.Value, INFINITE);
			throw std::runtime_error("Cannot resume tool process.");
		}
		const auto Deadline = std::chrono::steady_clock::now() + Request.Timeout;
		for (;;)
		{
			const bool bCancelled = Cancelled(Request);
			const bool bTimedOut = Request.Timeout.count() != 0 && std::chrono::steady_clock::now() >= Deadline;
			if (bCancelled || bTimedOut)
			{
				const unsigned Exit = bCancelled ? 130 : 124;
				TerminateJobObject(Job.Value, Exit);
				WaitForSingleObject(Process.Value, INFINITE);
				return {static_cast<int>(Exit), bCancelled ? ProcessExit::Cancelled : ProcessExit::TimedOut};
			}
			DWORD Code = 1;
			const auto Wait = WaitForSingleObject(Process.Value, 20);
			if (Wait == WAIT_TIMEOUT)
			{
				continue;
			}
			if (Wait != WAIT_OBJECT_0 || !GetExitCodeProcess(Process.Value, &Code))
			{
				throw std::runtime_error("Cannot wait for tool completion.");
			}
			return {static_cast<int>(Code), ProcessExit::Exited};
		}
	}
};
} // namespace

const IProcessRunner& NativeProcessRunner()
{
	static const Win32ProcessRunner Runner;
	return Runner;
}

bool ProcessInterrupted()
{
	return Interrupted.load(std::memory_order_relaxed);
}

std::uint32_t CurrentProcessId()
{
	return ::GetCurrentProcessId();
}
} // namespace Mod::Platform
