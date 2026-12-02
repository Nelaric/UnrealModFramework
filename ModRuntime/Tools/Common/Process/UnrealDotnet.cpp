// Copyright (c) 2026 Nelaric Contributors
#include "UnrealDotnet.h"

#include "Common/Files/Path.h"

#include <filesystem>
#include <stdexcept>
#include <string>
#include <string_view>

namespace Mod::BuildTool
{
namespace fs = std::filesystem;

fs::path UnrealDotnet::Find(const fs::path& Engine, const std::map<std::string, std::string>& Environment)
{
	const auto System = Environment.find("UE_USE_SYSTEM_DOTNET");
	if (System != Environment.end() && System->second == "1")
	{
		const auto Root = Environment.find("DOTNET_ROOT");
		if (Root == Environment.end() || Root->second.empty())
		{
			throw std::runtime_error("UE_USE_SYSTEM_DOTNET=1 requires DOTNET_ROOT.");
		}
		const auto Dotnet = Path::PathFromUtf8(Root->second) /
#ifdef _WIN32
		                    "dotnet.exe";
#else
		                    "dotnet";
#endif
		if (!fs::is_regular_file(Path::FileSystemPath(Dotnet)))
		{
			throw std::runtime_error("The requested system .NET is missing under DOTNET_ROOT.");
		}
		return Dotnet;
	}
#if defined(_WIN32)
	constexpr std::string_view Host = "win";
	constexpr std::string_view Executable = "dotnet.exe";
#elif defined(__APPLE__)
	constexpr std::string_view Host = "mac";
	constexpr std::string_view Executable = "dotnet";
#else
	constexpr std::string_view Host = "linux";
	constexpr std::string_view Executable = "dotnet";
#endif
#if defined(_M_ARM64) || defined(__aarch64__)
	constexpr std::string_view Architecture = "arm64";
#elif defined(_M_X64) || defined(__x86_64__)
	constexpr std::string_view Architecture = "x64";
#else
	throw std::runtime_error("Unsupported UBT build host architecture.");
	constexpr std::string_view Architecture = "";
#endif
	const fs::path Runtimes = Engine / "Binaries/ThirdParty/DotNet";
	const auto Find = [&](std::string_view Arch)
	{
		const std::string Runtime = std::string(Host) + "-" + std::string(Arch);
		fs::path Dotnet;
		if (!fs::is_directory(Path::FileSystemPath(Runtimes)))
		{
			return Dotnet;
		}
		for (const auto& Entry : fs::directory_iterator(Path::FileSystemPath(Runtimes)))
		{
			const fs::path Candidate = Runtimes / Entry.path().filename() / Runtime / Executable;
			if (Candidate > Dotnet && fs::is_regular_file(Path::FileSystemPath(Candidate)))
			{
				Dotnet = Candidate;
			}
		}
		return Dotnet;
	};
	fs::path Dotnet = Find(Architecture);
	if (Dotnet.empty() && Host == "win" && Architecture == "arm64")
	{
		Dotnet = Find("x64");
	}
	if (Dotnet.empty())
	{
		throw std::runtime_error("Cannot find the engine's bundled .NET for " + std::string(Host) + "-" +
		                         std::string(Architecture) + " under " + Path::PathToUtf8(Engine) + ".");
	}
	return Dotnet;
}
} // namespace Mod::BuildTool
