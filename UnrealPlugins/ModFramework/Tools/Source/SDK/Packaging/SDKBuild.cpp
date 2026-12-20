// Copyright (c) 2026 Nelaric Contributors
#include "SDKBuild.h"

#include "Host/Files/BuildLock.h"
#include "Common/Files/EditorSDKPaths.h"
#include "Host/Files/Executable.h"
#include "Host/Files/File.h"
#include "Host/Files/Path.h"
#include "Common/Process/BuildProgress.h"
#include "Execution/WorkflowPlan.h"
#include "SDK/Packaging/BuildProgress.h"
#include "SDK/Packaging/SDKProject.h"
#include "SDK/Packaging/Workspace.h"
#include "SDK/Bundle/BundleAssembly.h"
#include "SDK/Bundle/BundlePublisher.h"
#include "SDK/Bundle/BundleReuse.h"
#include "SDK/Editor/EditorPackage.h"
#include "SDK/Editor/PluginSources.h"
#include "SDK/Manifest/ContractValidator.h"
#include "SDK/Manifest/JsonDocument.h"
#include "SDK/Manifest/PortableNames.h"
#include "SDK/Manifest/SDKInputs.h"
#include "SDK/Manifest/SDKPlan.h"
#include "SDK/Manifest/TargetArtifacts.h"

#include <algorithm>
#include <filesystem>
#include <nlohmann/json.hpp>
#include <optional>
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

Json SDKBuild::Build(const std::function<Json(const fs::path&, const Json&)>& VerifyGame,
                     const std::function<void()>& BeforePublish, const fs::path& CancellationFile)
{
	using namespace Mod::BuildTool;
	const Json PlanResult = Plan();
	SDKRequest BuildRequest = Request;
	BuildRequest.CancellationFile = CancellationFile;
	const std::string Plugin = JsonDocument::Text(BuildRequest.Document, "pluginName");
	const auto GamePlugin = fs::path("Host/Plugins") / Plugin;
	const auto VerifyRuntime = [&](const fs::path& Descriptor)
	{
		auto Game = VerifyGame(Descriptor, BuildRequest.Contract);
		const auto& Link = Game.at("link");
		const auto& Content = BuildRequest.HostContentArtifact;
		const bool bHasContent = !Content.is_null();
		if (Link.contains("hostContentDigest") != bHasContent || Link.contains("contentBinary") != bHasContent ||
		    (bHasContent && (Link.at("hostContentDigest") != Content.at("hostContentDigest") ||
		                     Link.at("contentBinary").at("contentHash") != Game.at("imageSha256"))))
		{
			throw std::runtime_error("The linked SDK runtime does not match the host content contract.");
		}
		return Game;
	};
	const bool bCurrent = BuildRequest.Publication != SDKPublication::Versioned;
	const auto LockFile = bCurrent
	                          ? Tools::EditorSDKPaths::StateDirectory(BuildRequest.Project) / "Publish"
	                          : BuildRequest.Output.parent_path() /
	                                Path::PathFromUtf8("." + Path::PathToUtf8(BuildRequest.Output.filename()) + ".mst");
	BuildLock Lock(LockFile);
	if (!bCurrent && fs::exists(Path::FileSystemPath(BuildRequest.Output)))
	{
		Tools::BuildProgress Progress("ModTool sdk", 1 + (VerifyGame ? 1 : 0) + (BeforePublish ? 1 : 0));
		Progress.Advance("Validate the existing SDK bundle");
		auto Result = BundleReuse::ReuseBundle(BuildRequest);
		if (VerifyGame)
		{
			Progress.Advance("Verify the SDK Runtime in the Game target");
			VerifyRuntime(BuildRequest.Output / GamePlugin / (Plugin + ".uplugin"));
		}
		if (BeforePublish)
		{
			Progress.Advance("Finish the SDK task");
			BeforePublish();
		}
		return Result;
	}
	const fs::path& Bundle = BuildRequest.Output;
	Tools::BuildProgress Progress("ModTool sdk", VerifyGame ? 4 : 3);
	const Workspace Work(bCurrent ? BuildRequest.Project.parent_path() / "Intermediate/ModTools/SDK"
	                              : fs::temp_directory_path(),
	                     bCurrent ? Workspace::Layout::Fixed : Workspace::Layout::Temporary);
	SDKInputs::SnapshotArtifacts(BuildRequest, Work.Root / "Inputs");
	const auto Build = [&]() -> Json
	{
		Tools::WorkflowPlan Tasks;
		const auto Editor = EditorPackage::DescribeBuild(BuildRequest);
		const auto EditorSource = bCurrent ? Bundle : Bundle / "Plugins" / Plugin;
		const auto GameSource = (bCurrent ? Work.Root : Bundle) / GamePlugin;
		Progress.Advance(std::string(bCurrent ? "Build the SDK authoring plugin" : "Build the SDK authoring plugins") +
		                 " with UHT and UBT in " + Path::PathToUtf8(Work.Root));
		const auto EditorPlugin = Tasks.Add(
		    [&]
		    {
			    PluginSources::PrepareSDKSource(BuildRequest, EditorSource);
			    return EditorSource / (Plugin + ".uplugin");
		    });
		const auto BuiltEditor = Tasks.Add(
		    [&, EditorPlugin]
		    {
			    EditorPackage::BuildPreparedSDKPlugin(BuildRequest, Editor, Work.Root, EditorPlugin.Get());
			    return true;
		    },
		    {EditorPlugin.Producer()}, Tools::TaskResource::UnrealBuild);
		if (!bCurrent)
		{
			const auto DevelopmentPlugin = Tasks.Add(
			    [&]
			    {
				    return PluginSources::PrepareDevelopmentSource(
				        Bundle / "Plugins" / PluginSources::DevelopmentPluginName, &BuildRequest);
			    });
			Tasks.Add(
			    [&, DevelopmentPlugin]
			    {
				    const auto Dependency =
				        BuildRequest.LifecycleArtifact.is_null() ? fs::path{} : EditorSource / (Plugin + ".uplugin");
				    EditorPackage::BuildPreparedDevelopmentPlugin(Editor, Work.Root, DevelopmentPlugin.Get(),
				                                                  Dependency,
				                                                  !BuildRequest.HostContentArtifact.is_null());
				    return true;
			    },
			    {DevelopmentPlugin.Producer(), BuiltEditor.Producer()}, Tools::TaskResource::UnrealBuild);
		}
		std::optional<Tools::ArtifactRef<Json>> Game;
		if (!bCurrent || VerifyGame)
		{
			const auto GamePlugin = Tasks.Add(
			    [&]
			    {
				    PluginSources::PrepareSDKSource(BuildRequest, GameSource, true);
				    return GameSource / (Plugin + ".uplugin");
			    });
			if (VerifyGame)
			{
				Game = Tasks.Add(
				    [&, GamePlugin]
				    {
					    Progress.Advance("Verify the SDK Runtime in the Game target");
					    return VerifyRuntime(GamePlugin.Get());
				    },
				    {GamePlugin.Producer()}, Tools::TaskResource::UnrealBuild);
			}
		}
		Tasks.Add(
		    [&]
		    {
			    Progress.Advance("Write the SDK resources in the output directory");
			    if (BuildRequest.Publication != SDKPublication::AuthorRelease)
			    {
				    File::WriteFileAtomically(Bundle / "Build" / "Plan.json", PlanResult.dump(2) + "\n");
			    }
			    BundleAssembly::WriteSDKArtifacts(BuildRequest, Bundle);
			    return true;
		    });
		Tasks.Run();
		Progress.Advance("Finalize the verified SDK bundle");
		const auto Capabilities = BundleAssembly::WriteBundleManifest(BuildRequest, Bundle, Plugin,
		                                                              Game ? Game->Take() : Json(), BeforePublish);
		return {{"format", "UMF.SdkResult"},
		        {"schemaVersion", 0},
		        {"status", "Built"},
		        {"bundle", Mod::BuildTool::Path::PathToUtf8(BuildRequest.Output)},
		        {"inputFingerprint", BuildRequest.Fingerprint},
		        {"capabilities", Capabilities}};
	};
	if (bCurrent)
	{
		return BundlePublisher::BuildCurrent(Bundle, Build);
	}
	Workspace Output(Bundle, Workspace::Layout::Output);
	auto Result = Build();
	Output.KeepOutput();
	return Result;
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
	const bool bCurrent = Publication != SDKPublication::Versioned;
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
		Request.Output =
		    (PublicationRoot.empty() ? Tools::EditorSDKPaths::OutputDirectory(Request.Project) : PublicationRoot) /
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
	     {Request.Project, Request.ContractFile, Request.Dotnet, Request.AutomationTool,
	      EditorPackage::FindUnrealBuildTool(Request.AutomationTool), Executable::ExecutablePath()})
	{
		SDKInputs::AddInput(Request, Input);
	}
	if (fs::exists(Path::FileSystemPath(Request.File)))
	{
		SDKInputs::AddInput(Request, Request.File);
	}
	for (const char* Name : {"UnrealModFramework.LICENSE", "nlohmann.LICENSE.MIT", "Taskflow.LICENSE", "NOTICE.md"})
	{
		SDKInputs::AddInput(Request, Executable::ExecutablePath().parent_path() / "Licenses" / Name);
	}
	TargetArtifacts::ReadTargets(Request);
	for (const Json& Input : Request.Inputs)
	{
		if (Mod::BuildTool::Path::IsInside(Path::PathFromUtf8(Input.at("path").get<std::string>()), Request.Output))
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
