// Copyright (c) 2026 Nelaric Contributors
#include "EditorProcess.h"

#include "Host/Files/Path.h"
#include "Host/Process/ProcessArguments.h"

#include <algorithm>
#include <chrono>
#include <fstream>
#include <set>
#include <sstream>
#include <stdexcept>
#include <thread>
#include <vector>

#ifdef _WIN32
#include "Host/Process/Handle.h"

#include <Windows.h>
#include <TlHelp32.h>
#else
#include <cerrno>
#include <csignal>
#include <sys/wait.h>
#include <unistd.h>
#ifdef __APPLE__
#include <libproc.h>
#endif
#endif

namespace Mod::BuildTool
{
namespace fs = std::filesystem;

bool EditorProcess::IsLiveCodingActive(const fs::path& Executable)
{
#ifdef _WIN32
	auto Name = Executable.native();
	std::ranges::replace_if(Name, [](wchar_t Char) { return Char == L'/' || Char == L'\\' || Char == L':'; }, L'+');
	const auto MutexName = L"Global\\LiveCoding_" + Name;
	const Mod::BuildTool::Handle Mutex{OpenMutexW(SYNCHRONIZE, FALSE, MutexName.c_str())};
	return Mutex.Value || GetLastError() != ERROR_FILE_NOT_FOUND;
#else
	(void)Executable;
	return false;
#endif
}

namespace
{
bool SamePath(const fs::path& Left, const fs::path& Right)
{
	std::error_code Error;
	return !Left.empty() && fs::equivalent(Path::FileSystemPath(Left), Path::FileSystemPath(Right), Error);
}

#ifdef _WIN32
fs::path ProcessImage(HANDLE Process)
{
	std::wstring Path(32768, L'\0');
	DWORD Size = static_cast<DWORD>(Path.size());
	if (!QueryFullProcessImageNameW(Process, 0, Path.data(), &Size))
	{
		return {};
	}
	Path.resize(Size);
	return Path;
}
#else
#ifndef __APPLE__
fs::path ProcFile(std::uint32_t Pid, const char* File)
{
	return fs::path("/proc") / std::to_string(Pid) / File;
}
#endif

fs::path ProcessImage(std::uint32_t Pid)
{
#ifdef __APPLE__
	char Path[PROC_PIDPATHINFO_MAXSIZE]{};
	return proc_pidpath(static_cast<int>(Pid), Path, sizeof(Path)) > 0 ? fs::path(Path) : fs::path();
#else
	std::error_code Error;
	return fs::read_symlink(ProcFile(Pid, "exe"), Error);
#endif
}

std::string ProcessStart(std::uint32_t Pid)
{
#ifdef __APPLE__
	proc_bsdinfo Info{};
	if (proc_pidinfo(static_cast<int>(Pid), PROC_PIDTBSDINFO, 0, &Info, sizeof(Info)) != sizeof(Info) ||
	    Info.pbi_status == 5) // SZOMB
	{
		return {};
	}
	return std::to_string(Info.pbi_start_tvsec) + ":" + std::to_string(Info.pbi_start_tvusec);
#else
	std::ifstream Stat(ProcFile(Pid, "stat"));
	std::string Text;
	std::getline(Stat, Text);
	const auto End = Text.rfind(')');
	if (End == Text.npos)
	{
		return {};
	}
	std::istringstream Fields(Text.substr(End + 1));
	std::string Value;
	if (!(Fields >> Value) || Value == "Z")
	{
		return {};
	}
	for (int Index = 4; Index <= 22; ++Index)
	{
		if (!(Fields >> Value))
		{
			return {};
		}
	}
	return Value;
#endif
}
#endif
} // namespace

EditorProcess::EditorProcess(std::uint32_t Pid, const fs::path& Executable) : Pid(Pid)
{
	if (Pid == 0)
	{
		throw std::runtime_error("The Editor process ID is missing.");
	}
#ifdef _WIN32
	BuildTool::Handle Process{
	    OpenProcess(SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION, FALSE, static_cast<DWORD>(Pid))};
	if (Process.Value && SamePath(ProcessImage(Process.Value), Executable))
	{
		Handle = reinterpret_cast<std::intptr_t>(Process.Value);
		Process.Value = nullptr;
	}
#else
	if (SamePath(ProcessImage(Pid), Executable))
	{
		StartIdentity = ProcessStart(Pid);
	}
#endif
	if (!IsRunning())
	{
		throw std::runtime_error("The task could not identify its running host Editor.");
	}
}

EditorProcess::~EditorProcess()
{
#ifdef _WIN32
	if (Handle)
	{
		CloseHandle(reinterpret_cast<HANDLE>(Handle));
	}
#endif
}

bool EditorProcess::IsRunning() const
{
#ifdef _WIN32
	return Handle && WaitForSingleObject(reinterpret_cast<HANDLE>(Handle), 0) == WAIT_TIMEOUT;
#else
	return !StartIdentity.empty() && ProcessStart(Pid) == StartIdentity;
#endif
}

std::uint32_t EditorProcess::Launch(const fs::path& Executable, const fs::path& Project,
                                    const std::string& Configuration, const fs::path& TaskDirectory,
                                    const std::vector<std::string>& Flags)
{
	std::vector<std::string> Args{Path::PathToUtf8(Executable),
	                              Path::PathToUtf8(Project),
	                              "-UmfResumeDevelopment=" + Path::PathToUtf8(TaskDirectory.filename()),
	                              "-SkipCompile",
	                              "-stdout",
	                              "-NoLiveCoding",
	                              "-abslog=" + Path::PathToUtf8(TaskDirectory / "RestartedEditor.log")};
	for (const auto& Flag : Flags)
	{
		if (Flag != "-NullRHI" && Flag != "-Unattended" && Flag != "-NoP4" && Flag != "-NoSound")
		{
			throw std::runtime_error("Invalid Editor startup flag in SDK task.");
		}
		Args.push_back(Flag);
	}
	if (Configuration == "DebugGame")
	{
		Args.emplace_back("-debug");
	}
#ifdef _WIN32
	std::wstring Command;
	for (const auto& Arg : Args)
	{
		Command += Path::PathFromUtf8(ProcessArguments::QuoteMsvc(Arg)).wstring() + L" ";
	}
	STARTUPINFOW Startup{};
	Startup.cb = sizeof(Startup);
	PROCESS_INFORMATION Info{};
	if (!CreateProcessW(Executable.c_str(), Command.data(), nullptr, nullptr, FALSE, 0, nullptr,
	                    Project.parent_path().c_str(), &Startup, &Info))
	{
		throw std::runtime_error("Failed to restart the Editor (Windows error " + std::to_string(GetLastError()) +
		                         ").");
	}
	CloseHandle(Info.hThread);
	CloseHandle(Info.hProcess);
	return Info.dwProcessId;
#else
	std::vector<char*> Argv;
	for (auto& Arg : Args)
	{
		Argv.push_back(Arg.data());
	}
	Argv.push_back(nullptr);
	const auto Child = fork();
	if (Child == 0)
	{
		if (chdir(Project.parent_path().c_str()) == 0)
		{
			execv(Executable.c_str(), Argv.data());
		}
		_exit(126);
	}
	if (Child < 0)
	{
		throw std::runtime_error("Failed to launch the replacement Editor.");
	}
	const auto Pid = static_cast<std::uint32_t>(Child);
	const auto Deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
	while (std::chrono::steady_clock::now() < Deadline)
	{
		if (SamePath(ProcessImage(Pid), Executable))
		{
			return Pid;
		}
		int Status;
		if (waitpid(Child, &Status, WNOHANG) == Child)
		{
			break;
		}
		std::this_thread::sleep_for(std::chrono::milliseconds(20));
	}
	throw std::runtime_error("The replacement process did not start the verified Editor executable.");
#endif
}

void EditorProcess::RequireAvailable(const fs::path& Executable, const nlohmann::json& Modules)
{
	std::set<fs::path> Binaries;
	for (const auto& Value : Modules)
	{
		Binaries.insert(Path::PathFromUtf8(Value.get<std::string>()));
	}
	const auto Busy = [] { throw std::runtime_error("Another Editor has a host module open. Close it and retry."); };
#ifdef _WIN32
	const BuildTool::Handle Processes{CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0)};
	PROCESSENTRY32W Entry{};
	Entry.dwSize = sizeof(Entry);
	if (Processes.Value == INVALID_HANDLE_VALUE || !Process32FirstW(Processes.Value, &Entry))
	{
		throw std::runtime_error("Cannot check for other Editor processes.");
	}
	do
	{
		const std::wstring_view Name(Entry.szExeFile);
		if (Name != Executable.filename().wstring() && !Name.starts_with(L"UnrealEditor"))
		{
			continue;
		}
		const BuildTool::Handle Images{
		    CreateToolhelp32Snapshot(TH32CS_SNAPMODULE | TH32CS_SNAPMODULE32, Entry.th32ProcessID)};
		MODULEENTRY32W Image{};
		Image.dwSize = sizeof(Image);
		if (Images.Value == INVALID_HANDLE_VALUE)
		{
			if (GetLastError() == ERROR_ACCESS_DENIED)
			{
				throw std::runtime_error("Cannot inspect another running Editor's loaded modules.");
			}
			continue;
		}
		if (Module32FirstW(Images.Value, &Image))
		{
			do
			{
				if (Binaries.contains(fs::path(Image.szExePath)) ||
				    std::ranges::any_of(Binaries, [&](const auto& Path) { return SamePath(Path, Image.szExePath); }))
				{
					Busy();
				}
			} while (Module32NextW(Images.Value, &Image));
		}
	} while (Process32NextW(Processes.Value, &Entry));
#elif defined(__APPLE__)
	const int Bytes = proc_listpids(PROC_ALL_PIDS, 0, nullptr, 0);
	if (Bytes <= 0)
	{
		throw std::runtime_error("Cannot list processes for the Editor update.");
	}
	std::vector<pid_t> Pids(static_cast<std::size_t>(Bytes) / sizeof(pid_t) + 64);
	const int Count = proc_listpids(PROC_ALL_PIDS, 0, Pids.data(), static_cast<int>(Pids.size() * sizeof(pid_t)));
	for (int Index = 0; Index < Count / static_cast<int>(sizeof(pid_t)); ++Index)
	{
		const auto Pid = Pids[Index];
		const auto Name = ProcessImage(static_cast<std::uint32_t>(Pid)).filename().string();
		if (Name != Executable.filename().string() && !Name.starts_with("UnrealEditor"))
		{
			continue;
		}
		std::uint64_t Address = 0;
		proc_regionwithpathinfo Region{};
		while (proc_pidinfo(Pid, PROC_PIDREGIONPATHINFO, Address, &Region, sizeof(Region)) == sizeof(Region))
		{
			if (std::ranges::any_of(Binaries,
			                        [&](const auto& Path) { return SamePath(Path, Region.prp_vip.vip_path); }))
			{
				Busy();
			}
			Address = Region.prp_prinfo.pri_address + Region.prp_prinfo.pri_size;
		}
	}
#else
	for (const auto& Entry : fs::directory_iterator("/proc"))
	{
		const auto Name = Entry.path().filename().string();
		if (Name.empty() || Name.find_first_not_of("0123456789") != Name.npos)
		{
			continue;
		}
		const auto Image = ProcessImage(static_cast<std::uint32_t>(std::stoul(Name))).filename().string();
		if (Image != Executable.filename().string() && !Image.starts_with("UnrealEditor"))
		{
			continue;
		}
		std::ifstream Maps(Entry.path() / "maps");
		std::string Line;
		while (std::getline(Maps, Line))
		{
			const auto Begin = Line.find('/');
			if (Begin != Line.npos &&
			    std::ranges::any_of(Binaries, [&](const auto& Path) { return SamePath(Path, Line.substr(Begin)); }))
			{
				Busy();
			}
		}
	}
#endif
}
} // namespace Mod::BuildTool
