// Copyright (c) 2026 Nelaric Contributors
#include "SDKBuild.h"

#include "Common/Files/BuildLock.h"
#include "Common/Files/EditorSDKPaths.h"
#include "Common/Files/Executable.h"
#include "Common/Files/File.h"
#include "Common/Files/Path.h"
#include "Common/Process/BuildProgress.h"
#include "ModSDKTool/src/Build/BuildProgress.h"
#include "ModSDKTool/src/Build/PathRelations.h"
#include "ModSDKTool/src/Build/SDKInputCheck.h"
#include "ModSDKTool/src/Build/SDKProject.h"
#include "ModSDKTool/src/Build/Workspace.h"
#include "ModSDKTool/src/Bundle/BundleAssembly.h"
#include "ModSDKTool/src/Bundle/BundlePublisher.h"
#include "ModSDKTool/src/Bundle/BundleReuse.h"
#include "ModSDKTool/src/Editor/EditorPackage.h"
#include "ModSDKTool/src/Editor/PluginSources.h"
#include "ModSDKTool/src/Manifest/ContractValidator.h"
#include "ModSDKTool/src/Manifest/JsonDocument.h"
#include "ModSDKTool/src/Manifest/PortableNames.h"
#include "ModSDKTool/src/Manifest/SDKInputs.h"
#include "ModSDKTool/src/Manifest/SDKPlan.h"
#include "ModSDKTool/src/Manifest/TargetArtifacts.h"

#include <algorithm>
#include <filesystem>
#include <nlohmann/json.hpp>
#include <stdexcept>
#include <string>

namespace Mod::SDKTool
{
namespace fs = std::filesystem;
using Json = nlohmann::json;
using Mod::BuildTool::BuildLock;

namespace
{
std::string EditorPlatformDirectory(const Json& Editor)
{
	const auto Platform = JsonDocument::Text(Editor, "platform");
	const auto Architecture = JsonDocument::Text(Editor, "architecture");
	const std::string Name = Platform == "Win64" ? "Windows" : Platform == "Mac" ? "macOS" : "Linux";
	return Name + "_" + (Architecture == "x64" ? "x86_64" : "arm64");
}
} // namespace

void SDKBuild::ValidatePublishInputs() const
{
	using namespace Mod::BuildTool;
	SDKInputCheck::CheckInputs(Request);
	const std::string ExpectedFingerprint = Request.Fingerprint;
	SDKBuild Current(Request.Project, PublicationRoot, Profiles, Request.Publication);
	Current.Plan();
	if (Current.Request.Fingerprint != ExpectedFingerprint)
	{
		throw std::runtime_error("SDK generation inputs changed during assembly.");
	}
}

Json SDKBuild::Build(const std::function<Json(const fs::path&, const Json&)>& VerifyGame,
                     const std::function<void()>& ValidateBeforePublish)
{
	using namespace Mod::BuildTool;
	Json PlanResult = Plan();
	const std::string Plugin = JsonDocument::Text(Request.Document, "pluginName");
	const auto GamePlugin = fs::path("Host/Plugins") / Plugin;
	const bool bCurrent = Request.Publication == SDKPublication::Current;
	const auto LockFile = bCurrent ? Tools::EditorSDKPaths::StateDirectory(Request.Project) / "Publish"
	                               : Request.Output.parent_path() /
	                                     Path::PathFromUtf8("." + Path::PathToUtf8(Request.Output.filename()) + ".mst");
	BuildLock Lock(LockFile);
	if (bCurrent)
	{
		BundlePublisher::ValidateCurrentDestination(Request.Output.parent_path());
	}
	else if (fs::exists(Path::FileSystemPath(Request.Output)))
	{
		Tools::BuildProgress Progress("ModSDKTool", 1 + (VerifyGame ? 1 : 0) + (ValidateBeforePublish ? 1 : 0));
		Progress.Advance("Validate the existing SDK bundle");
		auto Result = BundleReuse::ReuseBundle(Request);
		if (VerifyGame)
		{
			Progress.Advance("Verify the SDK Runtime in the Game target");
			VerifyGame(Request.Output / GamePlugin / (Plugin + ".uplugin"), Request.Contract);
		}
		if (ValidateBeforePublish)
		{
			Progress.Advance("Recheck the Editor SDK inputs");
			ValidateBeforePublish();
		}
		return Result;
	}
	Tools::BuildProgress Progress("ModSDKTool", VerifyGame ? 5 : 4);
	const Workspace Work(bCurrent ? Request.Project.parent_path() / "Intermediate/ModTools/SDK"
	                              : fs::temp_directory_path(),
	                     bCurrent ? Workspace::Layout::Fixed : Workspace::Layout::Temporary);
	Progress.Advance(std::string(bCurrent ? "Build the SDK authoring plugin" : "Build the SDK authoring plugins") +
	                 " with UHT and UBT in " + Path::PathToUtf8(Work.Root));
	SDKInputCheck::CheckInputs(Request);
	const auto Packages = EditorPackage::BuildSDKPackages(Request, Work.Root, Plugin);
	Progress.Advance(bCurrent ? "Stage the SDK plugin and its resources" : "Stage the SDK packages and Runtime plugin");
	const fs::path Bundle = Work.Root / "Bundle";
	BundleAssembly::CopySDKPackages(Request, Packages, Plugin, Bundle);
	const auto GameSource = (bCurrent ? Work.Root : Bundle) / GamePlugin;
	if (!bCurrent || VerifyGame)
	{
		PluginSources::PrepareSDKSource(Request, GameSource, true);
	}
	Mod::BuildTool::File::WriteFileAtomically(Bundle / "Build" / "Plan.json", PlanResult.dump(2) + "\n");
	BundleAssembly::CopySDKNativeArtifacts(Request, Bundle);
	Progress.Advance("Verify the staged SDK inputs");
	ValidatePublishInputs();
	Json Game;
	if (VerifyGame)
	{
		Progress.Advance("Verify the SDK Runtime in the Game target");
		Game = VerifyGame(GameSource / (Plugin + ".uplugin"), Request.Contract);
	}
	Progress.Advance("Publish the verified SDK bundle");
	const auto Capabilities = BundleAssembly::WriteBundleManifest(Request, Bundle, Plugin, Game);
	if (ValidateBeforePublish)
	{
		ValidateBeforePublish();
	}
	BundlePublisher::Publish(Request, Bundle);
	return {{"format", "UMF.SdkResult"},
	        {"schemaVersion", 1},
	        {"status", "Built"},
	        {"bundle", Mod::BuildTool::Path::PathToUtf8(Request.Output)},
	        {"inputFingerprint", Request.Fingerprint},
	        {"capabilities", Capabilities}};
}

SDKBuild::SDKBuild(const fs::path& Directory) : SDKBuild(Directory, {}, {}, SDKPublication::Versioned)
{
}

SDKBuild::SDKBuild(const fs::path& Directory, fs::path PublicationRoot, Json Profiles, SDKPublication Publication)
    : PublicationRoot(std::move(PublicationRoot)), Profiles(std::move(Profiles)),
      Request(ReadRequest(Directory, Publication))
{
}

SDKRequest SDKBuild::ReadRequest(const fs::path& Directory, SDKPublication Publication) const
{
	using namespace Mod::BuildTool;
	SDKRequest Request;
	Request.Publication = Publication;
	SDKProject::Resolve(Directory, Profiles, Request);
	const bool bCurrent = Publication == SDKPublication::Current;
	Request.bDevelopment |= bCurrent || !PublicationRoot.empty();
	const Json& Document = Request.Document;
	if (Document.contains("nativeNamespace"))
	{
		PortableNames::Identifier(JsonDocument::Text(Document, "nativeNamespace"));
	}
	const std::string Plugin = JsonDocument::Text(Document, "pluginName");
	PortableNames::Identifier(Plugin);
	if (PortableNames::Fold(Plugin) == PortableNames::Fold(PluginSources::DevelopmentPluginName))
	{
		throw std::runtime_error("The generated SDK and independent development plugin need distinct names.");
	}
	const std::string Version = JsonDocument::Text(Document, "sdkVersion");
	if (Version.find_first_not_of("0123456789.") != std::string::npos || Version.front() == '.' ||
	    Version.back() == '.' || std::count(Version.begin(), Version.end(), '.') != 2 ||
	    Version.find("..") != std::string::npos)
	{
		throw std::runtime_error("sdkVersion must contain three numeric components.");
	}
	if (bCurrent)
	{
		Request.Output = Tools::EditorSDKPaths::OutputDirectory(Request.Project) /
		                 EditorPlatformDirectory(Document.at("editor")) / Plugin;
	}
	else if (!PublicationRoot.empty())
	{
		Request.Output = PublicationRoot / Plugin;
	}
	else
	{
		Request.Output = Request.bDevelopment
		                     ? Tools::EditorSDKPaths::OutputDirectory(Request.Project) / Plugin
		                     : Path::ResolvePath(Request.Project.parent_path(),
		                                         "Intermediate/ModTools/ModSDKTool/" + Plugin + "/" + Version);
	}

	JsonDocument::ReadJson(Request.Project);
	Request.Contract = JsonDocument::ReadJson(Request.ContractFile);
	ContractValidator::ValidateContract(Request);
	for (const fs::path& Input :
	     {Request.Project, Request.ContractFile, Request.MBT, Request.Dotnet, Request.AutomationTool,
	      EditorPackage::FindUnrealBuildTool(Request.AutomationTool), Executable::ExecutablePath()})
	{
		SDKInputs::AddInput(Request, Input);
	}
	if (fs::exists(Path::FileSystemPath(Request.File)))
	{
		SDKInputs::AddInput(Request, Request.File);
	}
	for (const char* Name : {"UnrealModFramework.LICENSE", "nlohmann.LICENSE.MIT", "NOTICE.md"})
	{
		SDKInputs::AddInput(Request, Executable::ExecutablePath().parent_path() / "Licenses" / Name);
	}
	TargetArtifacts::ReadTargets(Request);
	for (const Json& Input : Request.Inputs)
	{
		if (PathRelations::IsInside(Path::PathFromUtf8(Input.at("path").get<std::string>()), Request.Output))
		{
			throw std::runtime_error("SDK output would contain or replace an input.");
		}
	}
	std::sort(Request.Inputs.begin(), Request.Inputs.end(),
	          [](const Json& Left, const Json& Right) { return Left.at("path") < Right.at("path"); });
	return Request;
}

Json SDKBuild::Plan()
{
	BuildProgress::ReportStage("Plan", "Validating UBT generation and shared SDK inputs.");
	Request.Fingerprint = SDKPlan::FingerprintPlan(Request);
	if (Request.bDevelopment && Request.Publication == SDKPublication::Versioned &&
	    Request.Output.filename() != Request.Fingerprint)
	{
		Request.Output /= Request.Fingerprint;
	}
	return SDKPlan::MakeSDKPlan(Request);
}
} // namespace Mod::SDKTool
