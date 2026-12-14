// Copyright (c) 2026 Nelaric Contributors
/** @file AuthorToolchains.cpp
 * @brief Resolves a host-runnable WASI SDK independently of Unreal's Cook targets.
 */
#include "AuthorToolchains.h"

#include "Common/Hash/Hash.h"
#include "Host/Files/BuildLock.h"
#include "Host/Files/File.h"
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
	throw std::runtime_error("No bundled WASI SDK for this author host. Set WASI_SDK_PATH to a compatible SDK.");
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

// Owns only this download attempt. The published compiler directory outlives it.
class DownloadWorkspace
{
public:
	explicit DownloadWorkspace(const fs::path& Cache) : Root(Cache / ("umf-toolchain-" + TemporaryName::UniqueSuffix()))
	{
		if (!fs::create_directory(Root))
		{
			throw std::runtime_error("Cannot create a toolchain download directory.");
		}
	}
	~DownloadWorkspace()
	{
		std::error_code Error;
		fs::remove_all(Root, Error);
	}
	DownloadWorkspace(const DownloadWorkspace&) = delete;
	DownloadWorkspace& operator=(const DownloadWorkspace&) = delete;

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
	if (Result.Reason == ProcessExit::TimedOut || Result.ExitCode != 0)
	{
		throw std::runtime_error("Cannot prepare the WASI SDK with " + Path::PathToUtf8(Program) +
		                         ". Set WASI_SDK_PATH to an extracted WASI SDK 33 to provision it offline.");
	}
}

fs::path ProvisionCompiler(const AuthorToolchainProgress& Report)
{
	const auto Archive = SelectArchive();
	const std::string Name = std::string("wasi-sdk-33.0-") + Archive.Host;
	const auto Cache = ToolchainCache();
	const auto Destination = Cache / Name;
	const BuildLock Lock(Cache / (Name + ".lock"));
	if (fs::exists(Destination))
	{
		if (!fs::is_regular_file(Destination / ".archive-sha256") ||
		    File::ReadFile(Destination / ".archive-sha256") != Archive.Sha256)
		{
			throw std::runtime_error("Unrecognized WASI SDK cache entry: " + Path::PathToUtf8(Destination));
		}
		return Destination;
	}

#ifdef _WIN32
	const auto Curl = SystemDirectory() / "curl.exe";
	const auto Tar = SystemDirectory() / "tar.exe";
#else
	const fs::path Curl = "/usr/bin/curl";
	const fs::path Tar = "/usr/bin/tar";
#endif
	Report("Preparing " + Name + " for wasm32 C++ authoring.");
	const DownloadWorkspace Work(Cache);
	const auto FileName = Name + ".tar.gz";
	const auto Url = "https://github.com/WebAssembly/wasi-sdk/releases/download/wasi-sdk-33/" + FileName;
	RunTool(Curl,
	        {"--disable", "--fail", "--location", "--proto", "=https", "--proto-redir", "=https", "--connect-timeout",
	         "20", "--retry", "2", "--silent", "--show-error", "--output", FileName, Url},
	        Work.Root, 1800);
	if (Hash::HashFile(Work.Root / FileName) != Archive.Sha256)
	{
		throw std::runtime_error("WASI SDK archive SHA-256 mismatch: " + Url);
	}
	const auto Extracted = Work.Root / "sdk";
	fs::create_directory(Extracted);
	RunTool(Tar, {"-xzf", FileName, "-C", "sdk", "--strip-components=1"}, Work.Root, 900);
	if (!fs::is_directory(Extracted / "share/wasi-sysroot"))
	{
		throw std::runtime_error("The WASI SDK archive has no target sysroot: " + FileName);
	}
	File::WriteFileAtomically(Extracted / ".archive-sha256", Archive.Sha256);
	fs::rename(Extracted, Destination);
	return Destination;
}
} // namespace

std::vector<AuthorToolchain> DiscoverAuthorToolchains(const AuthorToolchainRequest& Request,
                                                      const AuthorToolchainProgress& Report)
{
#ifdef _WIN32
	auto Root = EnvironmentPath(L"WASI_SDK_PATH");
#else
	auto Root = EnvironmentPath("WASI_SDK_PATH");
#endif
	if (Root.empty())
	{
		Root = ProvisionCompiler(Report);
	}
	else if (Root.is_relative())
	{
		Root = Request.WorkingDirectory / Root;
	}
	if (!fs::is_directory(Root))
	{
		throw std::runtime_error("Missing WASI SDK directory: " + BuildTool::Path::PathToUtf8(Root));
	}
	return {{"Wasm", fs::canonical(Root)}};
}
} // namespace Mod::Platform
