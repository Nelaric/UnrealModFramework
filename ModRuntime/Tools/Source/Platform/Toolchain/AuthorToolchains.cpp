// Copyright (c) 2026 Nelaric Contributors
/** @file AuthorToolchains.cpp
 * @brief Resolves a host-runnable WASI SDK independently of Unreal's Cook targets.
 */
#include "AuthorToolchains.h"

#include "Common/Hash/Hash.h"
#include "Host/Files/BuildLock.h"
#include "Host/Files/Executable.h"
#include "Host/Files/Path.h"
#include "Host/Files/TemporaryName.h"
#include "Host/ProcessRunner.h"

#include <chrono>
#include <cstdlib>
#include <stdexcept>
#include <utility>

#ifdef _WIN32
#include <Windows.h>
#endif

namespace Mod::Platform
{
namespace fs = std::filesystem;
namespace
{
using namespace Mod::BuildTool;

// WASI SDK 33 ships matched libc++, libc++abi and compiler-rt archives.
// The archive is selected for the machine running the author Editor, never the cooked game.
struct CompilerArchive
{
	const char* Host;
	const char* Sha256;

	std::string FileName() const
	{
		return std::string("wasi-sdk-33.0-") + Host + ".tar.gz";
	}
};

CompilerArchive SelectArchive()
{
#if defined(_M_ARM64) || defined(__aarch64__) || defined(__arm64__)
#if defined(_WIN32)
	return {"arm64-windows", "2f457a62da1ce1a55e2ba77c450401b3551f27f04f0a87112b74c5aa8dd9504f"};
#elif defined(__APPLE__)
	return {"arm64-macos", "85c997a2665ead91673b5bb88b7d0df3fc8900df3bfa244f720d478187bbdc78"};
#elif defined(__linux__)
	return {"arm64-linux", "4f98ee738c7abb45c81a94d1461fc53cc569d1cd01498951c8184d841a027844"};
#endif
#elif defined(_M_X64) || defined(__x86_64__)
#if defined(_WIN32)
	return {"x86_64-windows", "df14ca2a2127c2d6b6be07e6f5549b3af9c1b3c0112430c200a4749970c59f06"};
#elif defined(__APPLE__)
	return {"x86_64-macos", "18f3f201ba9734e6a4455b0b6410690395a55e9ffa9f6f5066f66083a94b93b3"};
#elif defined(__linux__)
	return {"x86_64-linux", "0ba8b5bfaeb2adf3f29bab5841d76cf5318ab8e1642ea195f88baba1abd47bce"};
#endif
#endif
	throw std::runtime_error("No pinned WASI SDK archive is available for this author host.");
}

#ifdef _WIN32
fs::path EnvironmentPath(const wchar_t* Name)
{
	wchar_t* Value = nullptr;
	size_t Length = 0;
	_wdupenv_s(&Value, &Length, Name);
	const fs::path Result = Value ? Value : L"";
	std::free(Value);
	return Result;
}

fs::path SystemDirectory()
{
	wchar_t Buffer[MAX_PATH];
	const auto Length = GetSystemDirectoryW(Buffer, MAX_PATH);
	if (!Length || Length >= MAX_PATH)
	{
		throw std::runtime_error("Cannot find the Windows system tools.");
	}
	return fs::path(Buffer);
}
#else
fs::path EnvironmentPath(const char* Name)
{
	const auto* Value = std::getenv(Name);
	return Value ? fs::path(Value) : fs::path();
}
#endif

fs::path ToolchainCache()
{
#ifdef _WIN32
	auto Cache = EnvironmentPath(L"LOCALAPPDATA");
#else
	auto Cache = EnvironmentPath("XDG_CACHE_HOME");
	if (Cache.empty())
	{
		const auto Home = EnvironmentPath("HOME");
		if (!Home.empty())
		{
			Cache = Home / ".cache";
		}
	}
#endif
	if (!Cache.is_absolute())
	{
		Cache = fs::temp_directory_path();
	}
	Cache /= "UnrealModFramework/Toolchains";
	fs::create_directories(Cache);
	return Cache;
}

// A temporary sibling keeps cache publication atomic across volumes.
class ArchivePublication
{
public:
	explicit ArchivePublication(const fs::path& Cache)
	    : Root(Cache / ("umf-toolchain-" + TemporaryName::UniqueSuffix()))
	{
		if (!fs::create_directory(Root))
		{
			throw std::runtime_error("Cannot create the WASI SDK archive publication directory.");
		}
	}
	~ArchivePublication()
	{
		std::error_code Error;
		fs::remove_all(Root, Error);
	}
	ArchivePublication(const ArchivePublication&) = delete;
	ArchivePublication& operator=(const ArchivePublication&) = delete;

	const fs::path Root;
};

void RunTool(const fs::path& Program, std::vector<std::string> Arguments, const fs::path& Directory, unsigned Seconds)
{
	ProcessRequest Request;
	Request.Executable = Program;
	Request.Arguments = std::move(Arguments);
	Request.WorkingDirectory = Directory;
	Request.Timeout = std::chrono::seconds(Seconds);
	Request.bHideWindow = true;
	const auto Result = NativeProcessRunner().Run(Request);
	if (Result.Reason == ProcessExit::Cancelled)
	{
		throw std::runtime_error("WASI SDK preparation was cancelled.");
	}
	if (Result.Reason == ProcessExit::TimedOut)
	{
		throw std::runtime_error("WASI SDK preparation timed out running " + Path::PathToUtf8(Program));
	}
	if (Result.ExitCode != 0)
	{
		throw std::runtime_error("WASI SDK preparation failed running " + Path::PathToUtf8(Program) + " (exit " +
		                         std::to_string(Result.ExitCode) + ").");
	}
}

// Hash the private copy that tar will read. An extracted directory and
// its digest marker alone cannot authenticate tools, headers or libraries.
bool UseArchive(const fs::path& Candidate, const fs::path& PrivateCopy, const CompilerArchive& Archive,
                const AuthorToolchainProgress& Report)
{
	std::error_code Error;
	const auto File = Path::FileSystemPath(Candidate);
	if (!fs::is_regular_file(fs::symlink_status(File, Error)))
	{
		return false;
	}
	const auto Copy = Path::FileSystemPath(PrivateCopy);
	if (fs::copy_file(File, Copy, fs::copy_options::none, Error) && Hash::HashFile(Copy) == Archive.Sha256)
	{
		Report("Using verified WASI SDK archive " + Path::PathToUtf8(Candidate));
		return true;
	}
	fs::remove(Copy);
	Report("Ignoring unreadable or damaged WASI SDK archive " + Path::PathToUtf8(Candidate));
	return false;
}

void PrepareArchive(const AuthorToolchainRequest& Request, const CompilerArchive& Archive,
                    const AuthorToolchainProgress& Report)
{
	const auto FileName = Archive.FileName();
	const auto Local = Request.Workspace / FileName;
	const auto Cache = ToolchainCache();
	const BuildLock Lock(Cache / (std::string("wasi-sdk-33.0-") + Archive.Host + ".lock"));

	// Keep a valid download usable offline. A failed checksum leaves the
	// original entry untouched, including old unpacked installations.
	const auto Shared = Cache / FileName;
	if (UseArchive(Shared, Local, Archive, Report))
	{
		return;
	}
	const auto Repairs = Cache / Archive.Sha256;
	if (fs::is_directory(Repairs) && !Path::IsDirectoryLink(Repairs))
	{
		for (const auto& Entry : fs::directory_iterator(Repairs))
		{
			if (Entry.path().extension() == ".gz" && UseArchive(Entry.path(), Local, Archive, Report))
			{
				return;
			}
		}
	}
	for (const auto& Directory : {Executable::ExecutablePath().parent_path() / "Toolchains",
	                              Request.WorkingDirectory / "Plugins/ModRuntime/Tools/Toolchains"})
	{
		if (UseArchive(Directory / FileName, Local, Archive, Report))
		{
			return;
		}
	}
#ifdef _WIN32
	const auto Curl = SystemDirectory() / "curl.exe";
#else
	const fs::path Curl = "/usr/bin/curl";
#endif
	const auto Url = "https://github.com/WebAssembly/wasi-sdk/releases/download/wasi-sdk-33/" + FileName;
	Report("Downloading " + Url);
	RunTool(Curl,
	        {"--disable", "--fail", "--location", "--proto", "=https", "--proto-redir", "=https", "--connect-timeout",
	         "20", "--retry", "2", "--silent", "--show-error", "--output", FileName, Url},
	        Request.Workspace, 1800);
	if (Hash::HashFile(Local) != Archive.Sha256)
	{
		throw std::runtime_error("WASI SDK archive SHA-256 mismatch: " + Url);
	}

	// Publish only complete archives under the per-host build lock.
	auto Destination = Shared;
	if (fs::exists(fs::symlink_status(Shared)))
	{
		if (Path::IsDirectoryLink(Repairs))
		{
			throw std::runtime_error("Unexpected link in WASI SDK cache: " + Path::PathToUtf8(Repairs));
		}
		fs::create_directories(Repairs);
		Destination = Repairs / (TemporaryName::UniqueSuffix() + ".tar.gz");
	}
	const ArchivePublication Publish(Cache);
	const auto Pending = Publish.Root / FileName;
	fs::copy_file(Local, Pending);
	fs::rename(Pending, Destination);
}
} // namespace

std::vector<AuthorToolchain> DiscoverAuthorToolchains(const AuthorToolchainRequest& Request,
                                                      const AuthorToolchainProgress& Report)
{
	const auto Archive = SelectArchive();
	const auto FileName = Archive.FileName();
	const auto Extracted = Request.Workspace / "sdk";
	if (!fs::create_directory(Extracted))
	{
		throw std::runtime_error("Cannot create an exclusive WASI SDK extraction directory.");
	}
	PrepareArchive(Request, Archive, Report);
#ifdef _WIN32
	const auto Tar = SystemDirectory() / "tar.exe";
#else
	const fs::path Tar = "/usr/bin/tar";
#endif
	// Use relative ASCII names even when Windows uses a long, non-ASCII
	// profile path. Both bsdtar and GNU tar support this argument order.
	Report("Extracting " + FileName + " for wasm32 C++ authoring.");
	RunTool(Tar, {"-xzf", FileName, "--strip-components=1", "-C", "sdk"}, Request.Workspace, 900);
	const auto Root = fs::canonical(BuildTool::Path::FileSystemPath(Extracted));
	if (!fs::is_directory(Root / "share/wasi-sysroot"))
	{
		throw std::runtime_error("The WASI SDK archive has no target sysroot: " + FileName);
	}
	return {{"Wasm", Root}};
}
} // namespace Mod::Platform
