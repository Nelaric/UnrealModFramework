// Copyright (c) 2026 Nelaric Contributors
#include "SdkProject.h"

#include "Common/Files/Executable.h"
#include "Common/Files/Path.h"
#include "Common/Process/ProcessEnvironment.h"
#include "Common/Process/UnrealDotnet.h"
#include "ModSDKTool/src/Build/PathRelations.h"
#include "ModSDKTool/src/Build/SdkRequest.h"
#include "ModSDKTool/src/Manifest/JsonDocument.h"
#include "ModSDKTool/src/Manifest/SdkInputs.h"

#include <algorithm>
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

fs::path FindModBuildTool(const fs::path& ProjectRoot)
{
	const fs::path Tools = Mod::BuildTool::Executable::ExecutablePath().parent_path();
	for (const fs::path& Candidate : {Tools / BuildToolName, Tools.parent_path() / "ModBuildTool" / BuildToolName,
	                                  ProjectRoot / "Plugins/ModRuntime/Tools/build/ModBuildTool" / BuildToolName})
	{
		if (fs::is_regular_file(Path::FileSystemPath(Candidate)))
		{
			return fs::canonical(Path::FileSystemPath(Candidate));
		}
	}
	throw std::runtime_error("Cannot find ModBuildTool beside ModSDKTool or in the game's ModRuntime plugin.");
}

void ReadTargetRecords(SdkRequest& Request)
{
	const fs::path Intermediate = Request.Project.parent_path() / "Intermediate/ModTools/ModHeaderTool";
	const fs::path HostTargets = Path::FileSystemPath(Intermediate / "HostTargets");
	const fs::path Generated = Intermediate / "Generated";
	const std::string ProjectName = Path::PathToUtf8(Request.Project.stem());
	Json Targets = Json::array();
	fs::path Engine;
	for (const fs::path& Record : FindTargetRecords(HostTargets))
	{
		const Json Watch = JsonDocument::ReadJson(Record);
		JsonDocument::RequireFormat(Watch, "UMF.ModHostContextSet", {1});
		const auto Directory = Record.parent_path();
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
		const auto Variant = Directory.lexically_relative(HostTargets);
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

		if (Platform != HostPlatform || Architecture != HostArchitecture || Configuration != "Development")
		{
			continue;
		}
		const auto Descriptor = Directory / "Target.json";
		if (JsonDocument::ReadJson(Descriptor).at("target").at("type") != "Editor")
		{
			continue;
		}
		SdkInputs::AddInput(Request, Descriptor);
		const auto Candidate = Path::ResolvePath(Directory, JsonDocument::Text(Watch, "engineDirectory"));
		if (Engine.empty())
		{
			Engine = Candidate;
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
		throw std::runtime_error("Build the game's native Development Editor target to generate the SDK inputs.");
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
} // namespace

void SdkProject::Resolve(const fs::path& Directory, SdkRequest& Request)
{
	Request.Project = FindProject(Directory);
	Request.File = Request.Project.parent_path() / "Config" / "ModSDK.json";
	Request.Document = JsonDocument::ReadJson(Request.File);
	if (!Request.Document.is_object() || Request.Document.size() != 2 || !Request.Document.contains("pluginName") ||
	    !Request.Document.contains("sdkVersion"))
	{
		throw std::runtime_error("Config/ModSDK.json requires pluginName and sdkVersion.");
	}
	ReadTargetRecords(Request);
	Request.Mbt = FindModBuildTool(Request.Project.parent_path());
}
} // namespace Mod::SdkTool
