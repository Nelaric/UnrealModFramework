// Copyright (c) 2026 Nelaric Contributors
#include "SDKProject.h"

#include "Contracts/ArtifactProtocol.h"
#include "Common/Files/GameModConfig.h"
#include "Common/Files/ProjectDescriptor.h"
#include "Host/Files/Path.h"
#include "Host/Process/ProcessEnvironment.h"
#include "Target/GameTarget.h"
#include "Unreal/UnrealDotnet.h"
#include "Unreal/UnrealHost.h"
#include "SDK/Packaging/SDKRequest.h"
#include "SDK/Manifest/JsonDocument.h"
#include "SDK/Manifest/SDKInputs.h"

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <nlohmann/json.hpp>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace Mod::SDKTool
{
namespace fs = std::filesystem;
using Mod::BuildTool::Path;

namespace
{
fs::path FindProject(const fs::path& Directory)
{
	fs::path Project;
	for (const auto& Entry : fs::directory_iterator(Path::FileSystemPath(Directory)))
	{
		if (Entry.path().extension() == ".uproject" && Entry.is_regular_file())
		{
			if (!Project.empty())
			{
				throw std::runtime_error(
				    "The project directory contains more than one .uproject. Specify the file directly.");
			}
			Project = fs::canonical(Entry.path());
		}
	}
	if (Project.empty())
	{
		throw std::runtime_error("The project directory contains no .uproject file.");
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

void ReadTargetRecords(SDKRequest& Request, const Json& Profiles)
{
	const bool bContractOnly = Profiles.contains("contractRoot");
	Request.bContractOnly = bContractOnly;
	const auto HostRoot = Request.Project.parent_path() / "Intermediate/ModTools";
	const fs::path Intermediate = bContractOnly ? HostRoot / "SDKContracts" : HostRoot / "ModHeaderTool";
	if (bContractOnly &&
	    !Mod::BuildTool::Path::SamePath(Intermediate, Path::PathFromUtf8(JsonDocument::Text(Profiles, "contractRoot"))))
	{
		throw std::runtime_error("Invalid SDK contract-generation root.");
	}
	const fs::path HostTargets = Path::FileSystemPath(Intermediate / "HostTargets");
	const fs::path Generated = Intermediate / "Generated";
	const std::string ProjectName = Path::PathToUtf8(Request.Project.stem());
	Json Targets = Json::array();
	Json GameBackends;
	Json MobileBackends = Json::object();
	bool bPortableContent = false;
	fs::path Engine;
	for (const fs::path& Record : FindTargetRecords(HostTargets))
	{
		const auto Directory = Record.parent_path();
		const auto Variant = Directory.lexically_relative(HostTargets);
		if (!Profiles.is_null())
		{
			const auto Platform = JsonDocument::Text(Profiles, "platform");
			const auto Profile = [&](const char* Key, const char* Configuration, std::string_view Cpu) {
				return fs::path(JsonDocument::Text(Profiles, Key)) / Platform /
				       JsonDocument::Text(Profiles, Configuration) / Cpu;
			};
			const auto EditorConfig = bContractOnly ? "editorConfiguration" : "configuration";
			if (Variant != Profile("editor", EditorConfig, JsonDocument::Text(Profiles, "architecture")) &&
			    Variant != Profile("game", "configuration", Tools::GameTarget::DesktopArchitecture(Platform)))
			{
				continue;
			}
		}
		const Json Watch = JsonDocument::ReadJson(Record);
		JsonDocument::RequireFormat(Watch, "UMF.ModHostContextSet");
		if (!Mod::BuildTool::Path::SamePath(Path::ResolvePath(Directory, JsonDocument::Text(Watch, "project")),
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
		if (!Batch.is_object() || !Batch.contains("schemaVersion") || !Batch.at("schemaVersion").is_number_integer() ||
		    Batch.at("schemaVersion") != Tools::ArtifactProtocol::GeneratedArtifacts.Version)
		{
			continue;
		}
		JsonDocument::RequireFormat(Batch, Tools::ArtifactProtocol::GeneratedArtifacts.Name,
		                            Tools::ArtifactProtocol::GeneratedArtifacts.Version);
		const std::string Name = JsonDocument::Text(Batch, "target");
		const std::string Platform = JsonDocument::Text(Batch, "platform");
		const std::string Configuration = JsonDocument::Text(Batch, "configuration");
		const std::string Architecture = JsonDocument::Text(Batch, "architecture");
		const auto Expected = Generated / Variant / Path::PathFromUtf8(ProjectName + ".generated-artifacts.json");
		if (!Mod::BuildTool::Path::SamePath(fs::canonical(Path::FileSystemPath(Expected)), Manifest) ||
		    Path::PathToUtf8(Variant) != Name + "/" + Platform + "/" + Configuration + "/" + Architecture)
		{
			throw std::runtime_error("UBT generation does not match its target directory: " +
			                         Path::PathToUtf8(Manifest));
		}
		const auto Descriptor = Directory / "Target.json";
		const auto Rules = JsonDocument::ReadJson(Descriptor);
		const auto& Selected = Rules.at("target");
		const bool bEditor = Selected.at("type") == "Editor";
		const bool bSupported = bEditor ? Tools::GameTarget::IsEditorTarget(Platform, Architecture)
		                                : Tools::GameTarget::IsDesktopTarget(Platform, Architecture) ||
		                                      Tools::GameTarget::IsMobileTarget(Platform, Architecture);
		if (!bSupported)
		{
			throw std::runtime_error("Unsupported SDK target " + Platform + "/" + Architecture + " in " +
			                         Path::PathToUtf8(Manifest));
		}
		Targets.push_back({{"target", Name},
		                   {"platform", Platform},
		                   {"configuration", Configuration},
		                   {"architecture", Architecture},
		                   {"generatedManifest", Path::PathToUtf8(Manifest)}});
		SDKInputs::AddInput(Request, Record);
		SDKInputs::AddInput(Request, Descriptor);

		const bool bProfileGame = !Profiles.is_null() && Name == JsonDocument::Text(Profiles, "game");
		// Older API-only generations have no packaging settings. Only consume
		// platform overrides when this producer supplied a content identity.
		const bool bContentTarget = Batch.contains("hostContentDigest");
		bPortableContent |= bContentTarget;
		if (bContentTarget && (bProfileGame || Tools::GameTarget::IsMobile(Platform)))
		{
			if (Selected.at("name") != Name || Selected.at("platform") != Platform ||
			    Selected.at("configuration") != Configuration || Selected.at("architecture") != Architecture ||
			    (Selected.at("type") != "Game" && (bProfileGame || Selected.at("type") != "Client")))
			{
				throw std::runtime_error("The SDK Game descriptor does not match its generation.");
			}
			const auto& Backends = Rules.at("game").at("modBackends");
			if (bProfileGame)
			{
				GameBackends = Backends;
			}
			if (Tools::GameTarget::IsMobile(Platform))
			{
				const auto& Backend = Backends.at(Platform);
				if (MobileBackends.contains(Platform) && MobileBackends.at(Platform) != Backend)
				{
					throw std::runtime_error("Conflicting Game cook backends for " + Platform + ".");
				}
				MobileBackends[Platform] = Backend;
			}
		}
		if (!bEditor || Platform != Tools::UnrealHost::Platform || Architecture != Tools::UnrealHost::Architecture ||
		    Configuration != (bContractOnly ? JsonDocument::Text(Profiles, "editorConfiguration") : "Development"))
		{
			continue;
		}
		const auto Candidate = Path::ResolvePath(Directory, JsonDocument::Text(Watch, "engineDirectory"));
		if (Engine.empty())
		{
			Engine = Candidate;
			Request.Document["game"] = Rules.value("game", Json::object());
			if (!bContentTarget && !Request.Document.at("game").contains("projectName"))
			{
				Request.Document.at("game")["projectName"] = ProjectName;
			}
			Request.ContractFile =
			    Path::ResolveGeneratedPath(Manifest.parent_path(), "Contract/" + ProjectName + ".sdkcontract.json");
		}
		else if (!Mod::BuildTool::Path::SamePath(Engine, Candidate))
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
	if (bPortableContent)
	{
		// Prefer the Game's packaging configuration, including its CustomConfig.
		// Existing mobile generations can supply their own resolved target override.
		auto& Backends = Request.Document.at("game")["modBackends"];
		if (!GameBackends.is_null())
		{
			Backends = std::move(GameBackends);
		}
		Backends.update(MobileBackends);
		for (const auto* Platform : {"Win64", "Mac", "Linux", "IOS", "Android"})
		{
			const auto Backend = Backends.value(Platform, "");
			if (Backend != "IoStore" && Backend != "Pak")
			{
				throw std::runtime_error(std::string("Regenerate the SDK inputs for the ") + Platform +
				                         " Game packaging backend.");
			}
		}
	}

	Request.AutomationTool = Engine / "Binaries/DotNET/AutomationTool/AutomationTool.dll";
	Request.Dotnet =
	    Mod::BuildTool::UnrealDotnet::Find(Engine, Mod::BuildTool::ProcessEnvironment::CaptureEnvironment());
	const auto Modules = Engine / "Binaries" / Tools::UnrealHost::Platform / "UnrealEditor.modules";
	const auto BuildId = JsonDocument::Text(JsonDocument::ReadJson(Modules), "BuildId");
	SDKInputs::AddInput(Request, Modules);
	Request.Document["editor"] = {{"platform", Tools::UnrealHost::Platform},
	                              {"architecture", Tools::UnrealHost::Architecture},
	                              {"configuration", "Development"},
	                              {"modules", Path::PathToUtf8(Modules)},
	                              {"buildId", BuildId}};
	Request.Document["targets"] = std::move(Targets);
}

std::string DefaultPluginName(SDKRequest& Request)
{
	auto& Game = Request.Document.at("game");
	const auto ProjectId = Game.value("projectId", "");
	if (!ProjectId.empty() && Request.Publication == SDKPublication::Versioned)
	{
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

void SDKProject::Resolve(const fs::path& Directory, const Json& Profiles, SDKRequest& Request)
{
	Request.Project = Directory.extension() == ".uproject" ? fs::canonical(Directory) : FindProject(Directory);
	Request.File = Tools::GameModConfig::FileFor(Request.Project);
	Request.Document = Tools::GameModConfig::ReadSDK(Request.File);
	ReadTargetRecords(Request, Profiles);
	auto& Game = Request.Document.at("game");
	std::string ProjectId = Game.value("projectId", "");
	std::erase_if(ProjectId, [](char Character) { return Character == '-' || Character == '{' || Character == '}'; });
	if (ProjectId.size() == 32 && ProjectId.find_first_not_of("0123456789abcdefABCDEF") == ProjectId.npos &&
	    ProjectId != std::string(32, '0'))
	{
		std::ranges::transform(ProjectId, ProjectId.begin(),
		                       [](unsigned char Character) { return static_cast<char>(std::tolower(Character)); });
	}
	else
	{
		ProjectId.clear();
	}
	Game["projectId"] = ProjectId;
	if (!Request.Document.contains("pluginName"))
	{
		Request.Document["pluginName"] = DefaultPluginName(Request);
	}
	if (!Request.Document.contains("sdkVersion"))
	{
		Request.bDevelopment = true;
		Request.Document["sdkVersion"] = "0.0.0";
	}
}
} // namespace Mod::SDKTool
