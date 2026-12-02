// Copyright (c) 2026 Nelaric Contributors
#include "SdkProject.h"

#include "Common/Files/Executable.h"
#include "Common/Files/ExportModules.h"
#include "Common/Files/Path.h"
#include "Common/Files/ProjectDescriptor.h"
#include "Common/Process/ProcessEnvironment.h"
#include "Common/Process/UnrealDotnet.h"
#include "ModSDKTool/src/Build/PathRelations.h"
#include "ModSDKTool/src/Build/SdkRequest.h"
#include "ModSDKTool/src/Manifest/JsonDocument.h"
#include "ModSDKTool/src/Manifest/SdkInputs.h"

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <nlohmann/json.hpp>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace Mod::SdkTool
{
namespace fs = std::filesystem;
using Mod::BuildTool::Path;

namespace
{
#if defined(_WIN32)
constexpr char HostPlatform[] = "Win64";
constexpr char BuildToolName[] = "ModBuildTool.exe";
#elif defined(__APPLE__)
constexpr char HostPlatform[] = "Mac";
constexpr char BuildToolName[] = "ModBuildTool";
#elif defined(__aarch64__)
constexpr char HostPlatform[] = "LinuxArm64";
constexpr char BuildToolName[] = "ModBuildTool";
#else
constexpr char HostPlatform[] = "Linux";
constexpr char BuildToolName[] = "ModBuildTool";
#endif

#if defined(_M_ARM64) || defined(__aarch64__)
constexpr char HostArchitecture[] = "arm64";
#else
constexpr char HostArchitecture[] = "x64";
#endif

fs::path FindProject(const fs::path& Directory)
{
	fs::path Project;
	for (const auto& Entry : fs::directory_iterator(Path::FileSystemPath(Directory)))
	{
		if (Entry.path().extension() == ".uproject" && Entry.is_regular_file())
		{
			if (!Project.empty())
			{
				throw std::runtime_error("The current directory contains more than one .uproject.");
			}
			Project = fs::canonical(Entry.path());
		}
	}
	if (Project.empty())
	{
		throw std::runtime_error("Run ModSDKTool from the game directory containing its .uproject file.");
	}
	return Project;
}

std::vector<fs::path> FindTargetRecords(const fs::path& Directory)
{
	std::vector<fs::path> Records;
	if (!fs::is_directory(Directory))
	{
		return Records;
	}
	for (auto Entry = fs::recursive_directory_iterator(Directory); Entry != fs::recursive_directory_iterator(); ++Entry)
	{
		// Target, platform, configuration, and architecture are the four variant directories.
		if (Entry.depth() == 4)
		{
			Entry.disable_recursion_pending();
			if (Entry->path().filename() == "watch.json" && Entry->is_regular_file())
			{
				Records.push_back(Entry->path());
			}
		}
	}
	std::sort(Records.begin(), Records.end());
	return Records;
}

fs::path LocateBuildTool(const fs::path& Project)
{
	const fs::path Tools = Mod::BuildTool::Executable::ExecutablePath().parent_path();
	for (const fs::path& Candidate : {Tools / BuildToolName, Tools.parent_path() / "ModBuildTool" / BuildToolName})
	{
		if (fs::is_regular_file(Path::FileSystemPath(Candidate)))
		{
			return fs::canonical(Path::FileSystemPath(Candidate));
		}
	}
	const auto Plugin = Mod::Tools::ExportModules::FindProjectPlugin(Project, "ModRuntime");
	const auto BuildTool = Plugin.parent_path() / "Tools/build/ModBuildTool" / BuildToolName;
	if (!fs::is_regular_file(Path::FileSystemPath(BuildTool)))
	{
		throw std::runtime_error("Cannot find ModBuildTool beside ModSDKTool or in the game's ModRuntime plugin.");
	}
	return fs::canonical(Path::FileSystemPath(BuildTool));
}

void ReadTargetRecords(SdkRequest& Request, const Json& Profiles)
{
	const bool bContractOnly = Profiles.contains("contractRoot");
	Request.bContractOnly = bContractOnly;
	const auto HostRoot = Request.Project.parent_path() / "Intermediate/ModTools";
	const fs::path Intermediate = bContractOnly ? HostRoot / "SdkContracts" : HostRoot / "ModHeaderTool";
	if (bContractOnly &&
	    !PathRelations::SamePath(Intermediate, Path::PathFromUtf8(JsonDocument::Text(Profiles, "contractRoot"))))
	{
		throw std::runtime_error("Invalid SDK contract-generation root.");
	}
	const fs::path HostTargets = Path::FileSystemPath(Intermediate / "HostTargets");
	const fs::path Generated = Intermediate / "Generated";
	const std::string ProjectName = Path::PathToUtf8(Request.Project.stem());
	Json Targets = Json::array();
	fs::path Engine;
	for (const fs::path& Record : FindTargetRecords(HostTargets))
	{
		const auto Directory = Record.parent_path();
		const auto Variant = Directory.lexically_relative(HostTargets);
		if (!Profiles.is_null())
		{
			const auto Profile = [&](const char* Key, const char* Configuration)
			{
				return fs::path(JsonDocument::Text(Profiles, Key)) / JsonDocument::Text(Profiles, "platform") /
				       JsonDocument::Text(Profiles, Configuration) / JsonDocument::Text(Profiles, "architecture");
			};
			if (Variant != Profile("editor", bContractOnly ? "editorConfiguration" : "configuration") &&
			    Variant != Profile("game", "configuration"))
			{
				continue;
			}
		}
		const Json Watch = JsonDocument::ReadJson(Record);
		JsonDocument::RequireFormat(Watch, "UMF.ModHostContextSet", {1});
		if (!PathRelations::SamePath(Path::ResolvePath(Directory, JsonDocument::Text(Watch, "project")),
		                             Request.Project))
		{
			continue;
		}
		const auto Manifest = Path::ResolvePath(Directory, JsonDocument::Text(Watch, "generatedManifest"));
		if (!fs::is_regular_file(Path::FileSystemPath(Manifest)))
		{
			continue;
		}
		const Json Batch = JsonDocument::ReadJson(Manifest);
		if (Batch.value("schemaVersion", 0) != 5)
		{
			continue;
		}
		JsonDocument::RequireFormat(Batch, "UMF.GeneratedArtifacts", {5});
		const std::string Name = JsonDocument::Text(Batch, "target");
		const std::string Platform = JsonDocument::Text(Batch, "platform");
		const std::string Configuration = JsonDocument::Text(Batch, "configuration");
		const std::string Architecture = JsonDocument::Text(Batch, "architecture");
		const auto Expected = Generated / Variant / Path::PathFromUtf8(ProjectName + ".generated-artifacts.json");
		if (!PathRelations::SamePath(fs::canonical(Path::FileSystemPath(Expected)), Manifest) ||
		    Path::PathToUtf8(Variant) != Name + "/" + Platform + "/" + Configuration + "/" + Architecture)
		{
			throw std::runtime_error("UBT generation does not match its target directory: " +
			                         Path::PathToUtf8(Manifest));
		}
		Targets.push_back({{"target", Name},
		                   {"platform", Platform},
		                   {"configuration", Configuration},
		                   {"architecture", Architecture},
		                   {"generatedManifest", Path::PathToUtf8(Manifest)}});
		SdkInputs::AddInput(Request, Record);

		if (Platform != HostPlatform || Architecture != HostArchitecture ||
		    Configuration != (bContractOnly ? JsonDocument::Text(Profiles, "editorConfiguration") : "Development"))
		{
			continue;
		}
		const auto Descriptor = Directory / "Target.json";
		const auto Rules = JsonDocument::ReadJson(Descriptor);
		if (Rules.at("target").at("type") != "Editor")
		{
			continue;
		}
		SdkInputs::AddInput(Request, Descriptor);
		const auto Candidate = Path::ResolvePath(Directory, JsonDocument::Text(Watch, "engineDirectory"));
		if (Engine.empty())
		{
			Engine = Candidate;
			Request.Document["game"] = Rules.value("game", Json::object());
			Request.ContractFile =
			    Path::ResolveGeneratedPath(Manifest.parent_path(), "Contract/" + ProjectName + ".sdkcontract.json");
		}
		else if (!PathRelations::SamePath(Engine, Candidate))
		{
			throw std::runtime_error("The generated Development Editor targets use different UE installations.");
		}
	}
	if (Engine.empty())
	{
		throw std::runtime_error(bContractOnly
		                             ? "No native Editor contract generation matches this SDK task."
		                             : "Build the game's native Development Editor target to generate the SDK inputs.");
	}
	if (!Profiles.is_null() && Targets.size() != 2)
	{
		throw std::runtime_error("The development build requires matching Editor and Game generations.");
	}

	Request.AutomationTool = Engine / "Binaries/DotNET/AutomationTool/AutomationTool.dll";
	Request.Dotnet =
	    Mod::BuildTool::UnrealDotnet::Find(Engine, Mod::BuildTool::ProcessEnvironment::CaptureEnvironment());
	const auto Modules = Engine / "Binaries" / HostPlatform / "UnrealEditor.modules";
	const auto BuildId = JsonDocument::Text(JsonDocument::ReadJson(Modules), "BuildId");
	SdkInputs::AddInput(Request, Modules);
	Request.Document["editor"] = {{"platform", HostPlatform},
	                              {"architecture", HostArchitecture},
	                              {"configuration", "Development"},
	                              {"modules", Path::PathToUtf8(Modules)},
	                              {"buildId", BuildId}};
	Request.Document["targets"] = std::move(Targets);
}

std::string DefaultPluginName(SdkRequest& Request)
{
	auto& Game = Request.Document.at("game");
	std::string ProjectId = Game.value("projectId", "");
	std::erase_if(ProjectId, [](char Character) { return Character == '-' || Character == '{' || Character == '}'; });
	if (ProjectId.size() == 32 && ProjectId.find_first_not_of("0123456789abcdefABCDEF") == ProjectId.npos &&
	    ProjectId != std::string(32, '0'))
	{
		std::ranges::transform(ProjectId, ProjectId.begin(),
		                       [](unsigned char Character) { return static_cast<char>(std::tolower(Character)); });
		Game["projectId"] = ProjectId;
		return "GameModSDK_" + ProjectId;
	}
	const Json Project = Mod::Tools::ProjectDescriptor::Read(Request.Project);
	for (const auto& Module : Project.value("Modules", Json::array()))
	{
		if (Module.value("Type", "") == "Runtime")
		{
			const auto Name = JsonDocument::Text(Module, "Name");
			Game["primaryModule"] = Name;
			return Name + "ModSDK";
		}
	}
	return Path::PathToUtf8(Request.Project.stem()) + "ModSDK";
}
} // namespace

void SdkProject::Resolve(const fs::path& Directory, const Json& Profiles, SdkRequest& Request)
{
	Request.Project = Directory.extension() == ".uproject" ? fs::canonical(Directory) : FindProject(Directory);
	Request.File = Request.Project.parent_path() / "Config" / "ModSDK.json";
	Request.Document =
	    fs::exists(Path::FileSystemPath(Request.File)) ? JsonDocument::ReadJson(Request.File) : Json::object();
	if (!Request.Document.is_object() ||
	    std::ranges::any_of(
	        Request.Document.items(), [](const auto& Entry)
	        { return Entry.key() != "pluginName" && Entry.key() != "sdkVersion" && Entry.key() != "nativeNamespace"; }))
	{
		throw std::runtime_error("Config/ModSDK.json accepts pluginName, sdkVersion and nativeNamespace.");
	}
	ReadTargetRecords(Request, Profiles);
	if (!Request.Document.contains("pluginName"))
	{
		Request.Document["pluginName"] = DefaultPluginName(Request);
	}
	if (!Request.Document.contains("sdkVersion"))
	{
		Request.bDevelopment = true;
		Request.Document["sdkVersion"] = "0.0.0";
	}
	Request.Mbt = FindBuildTool(Request.Project);
}

fs::path SdkProject::FindBuildTool(const fs::path& Project)
{
	return LocateBuildTool(Project);
}
} // namespace Mod::SdkTool
