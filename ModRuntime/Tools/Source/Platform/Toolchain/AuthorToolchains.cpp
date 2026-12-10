// Copyright (c) 2026 Nelaric Contributors
#include "AuthorToolchains.h"

#include "Host/Files/BuildLock.h"
#include "Host/Files/File.h"
#include "Host/Files/Path.h"
#include "Host/Files/TemporaryName.h"
#include "Host/ProcessRunner.h"
#include "Common/Hash/Hash.h"

#include <chrono>
#include <cstdlib>
#include <nlohmann/json.hpp>
#include <stdexcept>
#include <string_view>
#include <utility>

#ifdef _WIN32
#include <Windows.h>
#endif

namespace Mod::Platform
{
namespace fs = std::filesystem;
#if defined(_WIN32) || defined(__APPLE__)
namespace
{
int RunTool(const fs::path& Program, std::vector<std::string> Arguments, const fs::path& Directory, unsigned Seconds)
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
		throw std::runtime_error("Toolchain preparation was cancelled.");
	}
	if (Result.Reason == ProcessExit::TimedOut)
	{
		throw std::runtime_error("A toolchain command timed out: " + BuildTool::Path::PathToUtf8(Program));
	}
	return Result.ExitCode;
}
} // namespace
#endif

#ifdef _WIN32
namespace
{
using namespace Mod::BuildTool;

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

fs::path EnvironmentPath(const wchar_t* Name)
{
	wchar_t* Value = nullptr;
	size_t Length = 0;
	_wdupenv_s(&Value, &Length, Name);
	const fs::path Path = Value ? Value : L"";
	std::free(Value);
	return Path;
}

fs::path ToolchainCache()
{
	auto Cache = EnvironmentPath(L"LOCALAPPDATA");
	if (Cache.empty())
	{
		Cache = fs::temp_directory_path();
	}
	Cache /= "UnrealModFramework/Toolchains";
	fs::create_directories(Cache);
	return Cache;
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

void DownloadVerified(const std::string& Url, const fs::path& Output, std::string_view Digest)
{
	const auto Curl = SystemDirectory() / "curl.exe";
	std::uintmax_t PreviousSize = 0;
	for (int Attempt = 0; Attempt < 4; ++Attempt)
	{
		const int Code =
		    RunTool(Curl,
		            {"--fail", "--location", "--proto", "=https", "--proto-redir", "=https", "--connect-timeout", "20",
		             "--silent", "--show-error", "--continue-at", "-", "--output", Path::PathToUtf8(Output), Url},
		            Output.parent_path(), 1800);
		if (!fs::is_regular_file(Output))
		{
			break;
		}
		if (Hash::HashFile(Output) == Digest)
		{
			return;
		}
		const auto Size = fs::file_size(Output);
		if (Code == 0 || Size <= PreviousSize)
		{
			break;
		}
		PreviousSize = Size;
	}
	throw std::runtime_error("Could not download a verified toolchain archive: " + Url);
}

bool HasWindowsCompilers(const fs::path& Root)
{
	return fs::is_regular_file(Root / "bin/x86_64-w64-mingw32-clang++.exe") &&
	       fs::is_regular_file(Root / "bin/aarch64-w64-mingw32-clang++.exe");
}

fs::path GetWindowsToolchain(const AuthorToolchainProgress& Report)
{
	constexpr auto Release = "20260616";
#if defined(_M_ARM64) || defined(__aarch64__)
	constexpr auto HostArch = "aarch64";
	constexpr auto Expected = "312593669435bd0bfc1a43ac3fba23c8b27e0610bade88b2738e5a01702a99ba";
#else
	constexpr auto HostArch = "x86_64";
	constexpr auto Expected = "b9b68a4d276e16fa25802aaba458e4638f64b3884c290aaccdc2d87083b6ca35";
#endif
	const std::string Name = std::string("llvm-mingw-") + Release + "-ucrt-" + HostArch;
	const auto Cache = ToolchainCache();
	const auto Destination = Cache / Name;
	const BuildLock Lock(Cache / (Name + ".lock"));
	if (HasWindowsCompilers(Destination) && fs::is_regular_file(Destination / ".archive-sha256") &&
	    File::ReadFile(Destination / ".archive-sha256") == Expected)
	{
		return Destination;
	}
	Report("Downloading the Windows native Mod compiler.");
	const DownloadWorkspace Work(Cache);
	const auto Archive = Work.Root / (Name + ".zip");
	const auto Url =
	    std::string("https://github.com/mstorsjo/llvm-mingw/releases/download/") + Release + "/" + Name + ".zip";
	DownloadVerified(Url, Archive, Expected);
	if (RunTool(SystemDirectory() / "tar.exe", {"-xf", Path::PathToUtf8(Archive)}, Work.Root, 600) != 0 ||
	    !HasWindowsCompilers(Work.Root / Name))
	{
		throw std::runtime_error("The LLVM-MinGW archive does not contain both Windows target compilers.");
	}
	if (fs::exists(Destination))
	{
		throw std::runtime_error("The SDK compiler cache is invalid: " + Path::PathToUtf8(Destination));
	}
	File::WriteFileAtomically(Work.Root / Name / ".archive-sha256", Expected);
	fs::rename(Work.Root / Name, Destination);
	return Destination;
}

bool HasLinuxCompilers(const fs::path& Candidate, std::string_view Version)
{
	if (Candidate.empty() || !fs::is_regular_file(Candidate / "ToolchainVersion.txt"))
	{
		return false;
	}
	const auto Text = File::ReadFile(Candidate / "ToolchainVersion.txt");
	const auto Start = Text.starts_with("\xef\xbb\xbf") ? 3 : 0;
	return Text.substr(Start, Text.find_first_of("\r\n", Start) - Start) == Version &&
	       fs::is_regular_file(Candidate / "x86_64-unknown-linux-gnu/bin/clang++.exe") &&
	       fs::is_regular_file(Candidate / "aarch64-unknown-linux-gnueabi/bin/clang++.exe");
}

fs::path FindLinuxToolchain(const fs::path& Engine, const std::string& Version)
{
	std::vector<fs::path> Candidates{EnvironmentPath(L"LINUX_MULTIARCH_ROOT"),
	                                 Engine / "Extras/ThirdPartyNotUE/SDKs/HostWin64/Linux_x64" / Version};
	const auto AutoSDK = EnvironmentPath(L"UE_SDKS_ROOT");
	if (!AutoSDK.empty())
	{
		Candidates.push_back(AutoSDK / "HostWin64/Linux_x64" / Version);
	}
	auto Drive = EnvironmentPath(L"SystemDrive");
	if (!Drive.empty())
	{
		Drive += L"\\";
		Candidates.push_back(Drive / "UnrealToolchains" / Version);
	}
	for (const auto& Candidate : Candidates)
	{
		if (HasLinuxCompilers(Candidate, Version))
		{
			return Candidate;
		}
	}
	return {};
}

fs::path GetArchiveReader(const fs::path& Work)
{
	const auto Installed = EnvironmentPath(L"ProgramFiles") / "7-Zip/7z.exe";
	if (Installed.is_absolute() && fs::is_regular_file(Installed))
	{
		return Installed;
	}
	const auto Installer = Work / "7z2606-x64.msi";
	DownloadVerified("https://github.com/ip7z/7zip/releases/download/26.06/7z2606-x64.msi", Installer,
	                 "6dc822569e777d9a3ecd5ffcbc22b55600af87e6c5d9810a64e8566cf5a4af9f");
	const auto Destination = Work / "ArchiveReader";
	if (RunTool(SystemDirectory() / "msiexec.exe",
	            {"/a", Path::PathToUtf8(Installer), "/qn", "TARGETDIR=" + Path::PathToUtf8(Destination)}, Work,
	            300) == 0)
	{
		for (const auto& File : fs::recursive_directory_iterator(Destination))
		{
			if (File.path().filename() == "7z.exe" && File.is_regular_file() &&
			    fs::is_regular_file(File.path().parent_path() / "7z.dll"))
			{
				return File.path();
			}
		}
	}
	throw std::runtime_error("Cannot extract the toolchain archive reader into the SDK workspace.");
}

fs::path DownloadLinuxToolchain(const std::string& Version, const AuthorToolchainProgress& Report)
{
	std::string_view Digest;
	if (Version == "v25_clang-18.1.0-rockylinux8")
	{
		Digest = "c1c7798900b434502091629ada194ac38ccf8b13a94e0d81f8c464e0c87d03f7";
	}
	else if (Version == "v26_clang-20.1.8-rockylinux8")
	{
		Digest = "02dee9f48cc65c5abbc9cc429271115f1cce68ebcef632db42ba4b5c9dbe2088";
	}
	else
	{
		return {};
	}
	const auto Cache = ToolchainCache();
	const auto Destination = Cache / Version;
	const BuildLock Lock(Cache / (Version + ".lock"));
	if (HasLinuxCompilers(Destination, Version))
	{
		return Destination;
	}
	Report("Downloading Unreal's Linux toolchain into the SDK cache.");
	const DownloadWorkspace Work(Cache);
	const auto Archive = Work.Root / (Version + ".exe");
	const auto Extracted = Work.Root / "Linux";
	DownloadVerified("https://cdn.unrealengine.com/CrossToolchain_Linux/" + Version + ".exe", Archive, Digest);
	const auto Reader = GetArchiveReader(Work.Root);
	if (RunTool(Reader, {"x", "-y", "-o" + Path::PathToUtf8(Extracted), Path::PathToUtf8(Archive)}, Work.Root, 1800) !=
	    0)
	{
		throw std::runtime_error("Cannot extract the verified Unreal Linux toolchain.");
	}
	fs::path Root;
	for (const auto& File : fs::recursive_directory_iterator(Extracted))
	{
		if (File.path().filename() == "ToolchainVersion.txt" && HasLinuxCompilers(File.path().parent_path(), Version))
		{
			Root = File.path().parent_path();
			break;
		}
	}
	if (Root.empty() || fs::exists(Destination))
	{
		throw std::runtime_error("Invalid Linux compiler archive or SDK cache: " + Path::PathToUtf8(Destination));
	}
	fs::rename(Root, Destination);
	return Destination;
}

fs::path GetLinuxToolchain(const AuthorToolchainRequest& Request, const AuthorToolchainProgress& Report)
{
	const auto& Engine = Request.Engine;
	const auto Version = nlohmann::json::parse(File::ReadFile(Engine / "Config/Linux/Linux_SDK.json"))
	                         .at("MainVersion")
	                         .get<std::string>();
	auto Toolchain = FindLinuxToolchain(Engine, Version);
	if (Toolchain.empty())
	{
		Toolchain = DownloadLinuxToolchain(Version, Report);
	}
	if (Toolchain.empty())
	{
		Report("Preparing the matching Unreal Engine Linux toolchain.");
		RunTool(Request.Dotnet,
		        {Path::PathToUtf8(Request.AutomationTool), "-WaitForUATMutex", "Turnkey", "-command=InstallSdk",
		         "-platform=Linux", "-NeededOnly", "-BestAvailable", "-unattended", "-nocompile"},
		        Request.WorkingDirectory, 1800);
		Toolchain = FindLinuxToolchain(Engine, Version);
	}
	if (Toolchain.empty())
	{
		throw std::runtime_error("Unreal Turnkey could not provide " + Version + " for both Linux targets.");
	}
	return Toolchain;
}
} // namespace
#endif

std::vector<AuthorToolchain> DiscoverAuthorToolchains(const AuthorToolchainRequest& Request,
                                                      const AuthorToolchainProgress& Report)
{
#ifdef _WIN32
	auto Linux = GetLinuxToolchain(Request, Report);
	return {{"Windows", GetWindowsToolchain(Report)}, {"Linux", std::move(Linux)}};
#elif defined(__APPLE__)
	(void)Report;
	if (RunTool("/usr/bin/xcrun", {"--sdk", "macosx", "--find", "clang++"}, Request.WorkingDirectory, 60) != 0)
	{
		throw std::runtime_error("The engine's macOS toolchain is unavailable.");
	}
	return {};
#else
	(void)Request;
	(void)Report;
	throw std::runtime_error("Copy-ready Mod author SDKs are built on Windows or macOS.");
#endif
}
} // namespace Mod::Platform
