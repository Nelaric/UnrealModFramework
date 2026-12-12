// Copyright (c) 2026 Nelaric Contributors
#include "UEInvocation.h"

#include "Host/Files/Path.h"
#include "Host/Process/Process.h"
#include "Target/GameTarget.h"
#include "Unreal/UnrealDotnet.h"
#include "Unreal/UnrealHost.h"
#include "HostBuild/ArchiveBuild/ContextDocument.h"
#include "HostBuild/Unreal/UEHookBuild.h"

#include <chrono>
#include <iostream>
#include <stdexcept>

namespace Mod::BuildTool
{
namespace fs = std::filesystem;

fs::path UEInvocation::EngineDirectory(const fs::path& Location)
{
	constexpr std::string_view UBT = "Binaries/DotNET/UnrealBuildTool/UnrealBuildTool.dll";
	const fs::path Root = fs::canonical(Path::FileSystemPath(Location));
	if (fs::is_regular_file(Path::FileSystemPath(Root / UBT)))
	{
		return Root;
	}
	if (fs::is_regular_file(Path::FileSystemPath(Root / "Engine" / UBT)))
	{
		return Root / "Engine";
	}
	throw std::runtime_error("UnrealBuildTool is missing from the specified engine.");
}

fs::path UEInvocation::Dotnet(const fs::path& Engine, const std::map<std::string, std::string>& Environment)
{
	return UnrealDotnet::Find(Engine, Environment);
}

fs::path UEInvocation::Editor(const fs::path& Engine)
{
	const auto EditorPath = Engine / "Binaries" / Tools::UnrealHost::Platform / Tools::UnrealHost::EditorProgram;
	if (!fs::is_regular_file(Path::FileSystemPath(EditorPath)))
	{
		throw std::runtime_error("Metadata export requires " + Path::PathToUtf8(EditorPath) +
		                         ". For a Game-only SDK, use 'ModTool build build-target-from-metadata' with a bundle "
		                         "from 'ModTool build prepare-metadata'.");
	}
	return EditorPath;
}

fs::path UEInvocation::Receipt(const fs::path& Project, const UEHookTarget& Target)
{
	const auto Directory = Project.parent_path() / "Binaries" / Target.Platform;
	const std::string Stem = Target.Target + "-" + Target.Platform + "-" + Target.Configuration;
	const std::vector<std::string> Names{Target.Target, Stem + "-" + Target.Architecture, Stem + Target.Architecture,
	                                     Stem};
	for (const auto& Name : Names)
	{
		const auto Receipt = Directory / (Name + ".target");
		if (!fs::is_regular_file(Path::FileSystemPath(Receipt)))
		{
			continue;
		}
		const auto Record = ContextDocument::ReadJson(Receipt);
		if (Record.at("TargetName") == Target.Target && Record.at("Platform") == Target.Platform &&
		    Record.at("Configuration") == Target.Configuration &&
		    (Tools::GameTarget::MatchesHostReceipt(Target.Platform, Target.Architecture,
		                                           ContextDocument::Text(Record, "Architecture"),
		                                           Record.value("TargetType", "")) ||
		     (!Record.contains("TargetType") &&
		      Tools::GameTarget::IsNativeHookImage(Target.Platform, Target.Architecture) &&
		      ContextDocument::Text(Record, "Architecture") == Target.Architecture)))
		{
			return Receipt;
		}
	}
	throw std::runtime_error("No UBT build receipt matches the requested target and architecture.");
}

void UEInvocation::Run(const fs::path& Executable, const std::vector<std::string>& Arguments, const fs::path& Directory,
                       const std::map<std::string, std::string>& Environment, std::string_view Stage)
{
	const auto Started = std::chrono::steady_clock::now();
	const int Exit = Process::RunProcess(Executable, Arguments, Directory, Environment);
	const auto Seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - Started).count();
	std::cerr << "UMF timing " << Stage << ' ' << Seconds << " s (exit " << Exit << ")\n";
	if (Exit != 0)
	{
		throw std::runtime_error(std::string(Stage) + " failed with exit code " + std::to_string(Exit) + ".");
	}
}
} // namespace Mod::BuildTool
