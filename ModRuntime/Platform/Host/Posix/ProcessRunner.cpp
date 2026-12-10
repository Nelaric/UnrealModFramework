// Copyright (c) 2026 Nelaric Contributors
#include "Host/ProcessRunner.h"

#include "Host/Files/Path.h"
#include "Host/Process/ProcessArguments.h"
#include "Host/Process/ProcessOutput.h"

#include <atomic>
#include <cerrno>
#include <csignal>
#include <fcntl.h>
#include <stdexcept>
#include <sys/wait.h>
#include <thread>
#include <unistd.h>

namespace Mod::Platform
{
namespace
{
using BuildTool::Path;
using BuildTool::ProcessArguments;
using BuildTool::ProcessOutput;

static_assert(std::atomic<int>::is_always_lock_free);
std::atomic<int> InterruptSignal{0};

void Interrupt(int Signal)
{
	InterruptSignal.store(Signal, std::memory_order_relaxed);
}

bool Cancelled(const ProcessRequest& Request)
{
	std::error_code Error;
	return ProcessInterrupted() || Request.Stop.stop_requested() ||
	       (!Request.CancellationFile.empty() && std::filesystem::is_regular_file(Request.CancellationFile, Error));
}

std::vector<char*> Pointers(std::vector<std::string>& Strings)
{
	std::vector<char*> Result;
	Result.reserve(Strings.size() + 1);
	for (auto& String : Strings)
	{
		Result.push_back(String.data());
	}
	Result.push_back(nullptr);
	return Result;
}

class PosixProcessRunner final : public IProcessRunner
{
public:
	PosixProcessRunner()
	{
		struct sigaction Handler
		{
		};
		Handler.sa_handler = Interrupt;
		sigemptyset(&Handler.sa_mask);
		if (sigaction(SIGINT, &Handler, &PreviousInt) != 0)
		{
			throw std::runtime_error("Cannot register SIGINT for tool cancellation.");
		}
		if (sigaction(SIGTERM, &Handler, &PreviousTerm) != 0)
		{
			sigaction(SIGINT, &PreviousInt, nullptr);
			throw std::runtime_error("Cannot register SIGTERM for tool cancellation.");
		}
	}

	~PosixProcessRunner() override
	{
		sigaction(SIGINT, &PreviousInt, nullptr);
		sigaction(SIGTERM, &PreviousTerm, nullptr);
	}

	ProcessResult Run(const ProcessRequest& Request) const override
	{
		if (Cancelled(Request))
		{
			return {130, ProcessExit::Cancelled};
		}
		std::vector<std::string> Arguments{Path::PathToUtf8(Request.Executable)};
		for (const auto& Argument : Request.Arguments)
		{
			ProcessArguments::RequireArgument(Argument);
			Arguments.push_back(Argument);
		}
		std::vector<std::string> Environment;
		if (Request.Environment)
		{
			for (const auto& [Name, Value] : *Request.Environment)
			{
				Environment.push_back(Name + "=" + Value);
			}
		}
		const auto Argv = Pointers(Arguments);
		const auto Envp = Pointers(Environment);
		const auto* Executable = Request.Executable.c_str();
		const auto* WorkingDirectory = Request.WorkingDirectory.c_str();
		char* const* Argp = Argv.data();
		char* const* Env = Request.Environment ? Envp.data() : nullptr;
		const ProcessOutput Output(Request.Output);
		const bool bCloseInput = Request.bHideWindow;
		// SAFETY: Prepare argument storage, environment and absolute output
		// paths before fork. The child uses them directly while entering exec.
		const pid_t Child = fork();
		if (Child == 0)
		{
			signal(SIGINT, SIG_DFL);
			signal(SIGTERM, SIG_DFL);
			setpgid(0, 0);
			if (bCloseInput)
			{
				const int Input = open("/dev/null", O_RDONLY);
				if (Input < 0 || dup2(Input, STDIN_FILENO) < 0)
				{
					_exit(126);
				}
				if (Input != STDIN_FILENO)
				{
					close(Input);
				}
			}
			if (chdir(WorkingDirectory) != 0 || !Output.RedirectInChild())
			{
				_exit(126);
			}
			if (Env)
			{
				execve(Executable, Argp, Env);
			}
			else
			{
				execv(Executable, Argp);
			}
			_exit(127);
		}
		if (Child < 0)
		{
			throw std::runtime_error("Cannot start tool: " + Arguments.front());
		}
		// LIFETIME: Set the group on both sides of fork so cancellation can
		// target the child group across the fork and exec scheduling race.
		setpgid(Child, Child);
		const auto Deadline = std::chrono::steady_clock::now() + Request.Timeout;
		int Status = 0;
		for (;;)
		{
			const auto Wait = waitpid(Child, &Status, WNOHANG);
			if (Wait == Child)
			{
				const int Exit = WIFEXITED(Status) ? WEXITSTATUS(Status) : 128 + WTERMSIG(Status);
				return {Exit, ProcessExit::Exited};
			}
			if (Wait < 0 && errno != EINTR)
			{
				throw std::runtime_error("Cannot wait for tool completion: " + Arguments.front());
			}
			const bool bCancelled = Cancelled(Request);
			const bool bTimedOut = Request.Timeout.count() != 0 && std::chrono::steady_clock::now() >= Deadline;
			if (bCancelled || bTimedOut)
			{
				if (kill(-Child, SIGKILL) < 0)
				{
					kill(Child, SIGKILL);
				}
				while (waitpid(Child, &Status, 0) < 0 && errno == EINTR)
				{
				}
				return bCancelled ? ProcessResult{130, ProcessExit::Cancelled}
				                  : ProcessResult{124, ProcessExit::TimedOut};
			}
			std::this_thread::sleep_for(std::chrono::milliseconds(20));
		}
	}

private:
	struct sigaction PreviousInt
	{
	};
	struct sigaction PreviousTerm
	{
	};
};
} // namespace

const IProcessRunner& NativeProcessRunner()
{
	static const PosixProcessRunner Runner;
	return Runner;
}

bool ProcessInterrupted()
{
	return InterruptSignal.load(std::memory_order_relaxed) != 0;
}

std::uint32_t CurrentProcessId()
{
	return static_cast<std::uint32_t>(getpid());
}
} // namespace Mod::Platform
