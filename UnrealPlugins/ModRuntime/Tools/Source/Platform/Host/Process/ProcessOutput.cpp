// Copyright (c) 2026 Nelaric Contributors
#include "ProcessOutput.h"

#include "Host/Files/Path.h"

#include <cstdio>
#include <cstdint>
#include <filesystem>
#include <stdexcept>
#include <string>

#ifdef _WIN32
#include <Windows.h>
#include <fcntl.h>
#include <io.h>
#else
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace Mod::BuildTool
{
namespace fs = std::filesystem;

void ProcessOutput::RedirectDiagnostics(const fs::path& Path)
{
	const auto NativePath = Mod::BuildTool::Path::FileSystemPath(Path);
#ifdef _WIN32
	FILE* Log = nullptr;
	if (_wfreopen_s(&Log, L"NUL", L"w", stderr) != 0)
	{
		throw std::runtime_error("Cannot initialize tool diagnostics.");
	}
	const HANDLE File =
	    CreateFileW(NativePath.c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
	                CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
	if (File == INVALID_HANDLE_VALUE)
	{
		throw std::runtime_error("Cannot create the task log.");
	}
	const int Descriptor = _open_osfhandle(reinterpret_cast<std::intptr_t>(File), _O_WRONLY | _O_BINARY);
	if (Descriptor < 0)
	{
		CloseHandle(File);
		throw std::runtime_error("Cannot attach the task log.");
	}
	const bool bRedirected = _dup2(Descriptor, _fileno(stderr)) == 0;
	_close(Descriptor);
	if (!bRedirected || !SetStdHandle(STD_ERROR_HANDLE, reinterpret_cast<HANDLE>(_get_osfhandle(_fileno(stderr)))))
#else
	if (std::freopen(NativePath.c_str(), "w", stderr) == nullptr)
#endif
	{
		throw std::runtime_error("Cannot open the task log.");
	}
}

#ifdef _WIN32
ProcessOutput::ProcessOutput(const fs::path& File)
{
	if (!File.empty())
	{
		const fs::path NativePath = Path::FileSystemPath(File);
		SECURITY_ATTRIBUTES Security{sizeof(Security), nullptr, TRUE};
		Output.Value = CreateFileW(NativePath.c_str(), GENERIC_WRITE, FILE_SHARE_READ, &Security, CREATE_NEW,
		                           FILE_ATTRIBUTE_NORMAL, nullptr);
		if (Output.Value == INVALID_HANDLE_VALUE)
		{
			const auto Error = GetLastError();
			throw std::runtime_error("Cannot create tool result file: " + Path::PathToUtf8(File) + " (Windows error " +
			                         std::to_string(Error) + ").");
		}
	}
}

HANDLE ProcessOutput::GetHandle(HANDLE Diagnostics) const
{
	return Output.Value == nullptr ? Diagnostics : Output.Value;
}
#else
ProcessOutput::ProcessOutput(const fs::path& File) : Output(File.empty() ? fs::path{} : fs::absolute(File))
{
}

bool ProcessOutput::RedirectInChild() const
{
	if (Output.empty())
	{
		return dup2(STDERR_FILENO, STDOUT_FILENO) >= 0;
	}
	const int File = open(Output.c_str(), O_WRONLY | O_CREAT | O_EXCL, S_IRUSR | S_IWUSR);
	if (File < 0)
	{
		return false;
	}
	const bool bRedirected = dup2(File, STDOUT_FILENO) >= 0;
	if (File != STDOUT_FILENO)
	{
		close(File);
	}
	return bRedirected;
}
#endif
} // namespace Mod::BuildTool
