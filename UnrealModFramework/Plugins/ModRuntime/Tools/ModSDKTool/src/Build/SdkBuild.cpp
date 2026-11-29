// Copyright (c) 2026 Nelaric Contributors
#include "SdkBuild.h"

#include "Common/Files/BuildLock.h"
#include "Common/Files/Executable.h"
#include "Common/Files/File.h"
#include "Common/Files/Path.h"
#include "ModSDKTool/src/Build/BuildProgress.h"
#include "ModSDKTool/src/Build/PathRelations.h"
#include "ModSDKTool/src/Build/SdkInputCheck.h"
#include "ModSDKTool/src/Build/SdkProject.h"
#include "ModSDKTool/src/Build/Workspace.h"
#include "ModSDKTool/src/Bundle/BundleAssembly.h"
#include "ModSDKTool/src/Bundle/BundlePublisher.h"
#include "ModSDKTool/src/Bundle/BundleReuse.h"
#include "ModSDKTool/src/Editor/EditorPackage.h"
#include "ModSDKTool/src/Editor/PluginSources.h"
#include "ModSDKTool/src/Manifest/ContractValidator.h"
#include "ModSDKTool/src/Manifest/JsonDocument.h"
#include "ModSDKTool/src/Manifest/PortableNames.h"
#include "ModSDKTool/src/Manifest/SdkInputs.h"
#include "ModSDKTool/src/Manifest/SdkPlan.h"
#include "ModSDKTool/src/Manifest/TargetArtifacts.h"

#include <algorithm>
#include <filesystem>
#include <nlohmann/json.hpp>
#include <stdexcept>
#include <string>

namespace Mod::SdkTool
{
namespace fs = std::filesystem;
using Json = nlohmann::json;
using Mod::BuildTool::BuildLock;

void SdkBuild::ValidatePublishInputs() const
{
	using namespace Mod::BuildTool;
	SdkInputCheck::CheckInputs(Request);
	const std::string ExpectedFingerprint = Request.Fingerprint;
	SdkBuild Current(Request.Project.parent_path());
	Current.Plan();
	if (Current.Request.Fingerprint != ExpectedFingerprint)
	{
		throw std::runtime_error("SDK generation inputs changed during assembly.");
	}
}

Json SdkBuild::Build()
{
	using namespace Mod::BuildTool;
	Json PlanResult = Plan();
	BuildLock Lock(
	    Request.Output.parent_path() /
	    Mod::BuildTool::Path::PathFromUtf8("." + Mod::BuildTool::Path::PathToUtf8(Request.Output.filename()) + ".mst"));
	if (fs::exists(Request.Output))
	{
		return BundleReuse::ReuseBundle(Request);
	}
	const Workspace Work(fs::temp_directory_path());
	SdkInputCheck::CheckInputs(Request);
	const std::string Plugin = JsonDocument::Text(Request.Document, "pluginName");
	const auto Packages = EditorPackage::BuildSdkPackages(Request, Work.Root, Plugin);
	const fs::path Bundle = Work.Root / "Bundle";
	BundleAssembly::CopySdkPackages(Request, Packages, Plugin, Bundle);
	PluginSources::PrepareSdkSource(Request, Bundle / "Host" / "Plugins" / Plugin, true);
	Mod::BuildTool::File::WriteFileAtomically(Bundle / "Build" / "Plan.json", PlanResult.dump(2) + "\n");
	BundleAssembly::CopySdkNativeArtifacts(Request, Bundle);
	const auto Capabilities = BundleAssembly::WriteBundleManifest(Request, Bundle, Plugin);
	ValidatePublishInputs();
	BuildProgress::ReportStage("Publish", "Publishing verified authoring artifacts; game binding is not asserted.");
	BundlePublisher::Publish(Request, Bundle);
	return {{"format", "UMF.SdkResult"},
	        {"schemaVersion", 1},
	        {"status", "Built"},
	        {"bundle", Mod::BuildTool::Path::PathToUtf8(Request.Output)},
	        {"inputFingerprint", Request.Fingerprint},
	        {"capabilities", Capabilities}};
}

SdkBuild::SdkBuild(const fs::path& Directory) : Request(ReadRequest(Directory))
{
}

SdkRequest SdkBuild::ReadRequest(const fs::path& Directory)
{
	using namespace Mod::BuildTool;
	SdkRequest Request;
	SdkProject::Resolve(Directory, Request);
	const Json& Document = Request.Document;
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
	Request.Output =
	    Path::ResolvePath(Request.Project.parent_path(), "Intermediate/ModTools/ModSDKTool/" + Plugin + "/" + Version);

	JsonDocument::ReadJson(Request.Project);
	Request.Contract = JsonDocument::ReadJson(Request.ContractFile);
	ContractValidator::ValidateContract(Request);
	for (const fs::path& Input :
	     {Request.File, Request.Project, Request.ContractFile, Request.Mbt, Request.Dotnet, Request.AutomationTool,
	      EditorPackage::FindUnrealBuildTool(Request.AutomationTool), Executable::ExecutablePath()})
	{
		SdkInputs::AddInput(Request, Input);
	}
	for (const char* Name : {"UnrealModFramework.LICENSE", "nlohmann.LICENSE.MIT", "NOTICE.md"})
	{
		SdkInputs::AddInput(Request, Executable::ExecutablePath().parent_path() / "Licenses" / Name);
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

Json SdkBuild::Plan()
{
	BuildProgress::ReportStage("Plan", "Validating UBT generation and shared SDK inputs.");
	Request.Fingerprint = SdkPlan::FingerprintPlan(Request);
	return SdkPlan::MakeSdkPlan(Request);
}
} // namespace Mod::SdkTool
