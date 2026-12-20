// Copyright (c) 2026 Nelaric Contributors
#include "BundleAssembly.h"

#include "Host/Files/File.h"
#include "Host/Files/Path.h"
#include "SDK/Packaging/StageFiles.h"
#include "SDK/Bundle/BundleInventory.h"
#include "SDK/Bundle/SDKBundle.h"
#include "SDK/Generation/NativeSDKWriter.h"
#include "SDK/Manifest/JsonDocument.h"
#include "SDK/Manifest/PortableNames.h"
#include "SDK/Manifest/SDKPlan.h"

#include <filesystem>
#include <nlohmann/json.hpp>
#include <stdexcept>
#include <string>

namespace Mod::SDKTool
{
namespace fs = std::filesystem;
using Json = nlohmann::json;

void BundleAssembly::WriteSDKArtifacts(const SDKRequest& Request, const fs::path& Bundle)
{
	using Mod::BuildTool::Path;
	if (Request.Publication == SDKPublication::Versioned)
	{
		Mod::BuildTool::File::WriteFileAtomically(Bundle / "Contract" / "SDKContract.json",
		                                          Request.Contract.dump(2) + "\n");
		for (const Json* Artifact : {&Request.LifecycleArtifact, &Request.ConnectionArtifact})
		{
			if (!Artifact->is_null())
			{
				StageFiles::CopyFile(Path::PathFromUtf8(JsonDocument::Text(*Artifact, "sourcePath")),
				                     Path::ResolveGeneratedPath(Bundle, JsonDocument::Text(*Artifact, "relativePath")));
			}
		}
	}
	WriteNativeAuthoringFiles(Request, Bundle);
}

Json BundleAssembly::WriteBundleManifest(const SDKRequest& Request, const fs::path& Bundle, const std::string& Plugin,
                                         const Json& GameVerification, const std::function<void()>& BeforePublish)
{
	const bool bGameBuilt = !GameVerification.is_null();
	const bool bHasContent = !Request.HostContentArtifact.is_null();
	const bool bHostLinked = bGameBuilt && (bHasContent || !GameVerification.at("link").at("binaries").empty());
	if (bGameBuilt && Request.Publication != SDKPublication::AuthorRelease)
	{
		Mod::BuildTool::File::WriteFileAtomically(Bundle / "Build" / "DevelopmentGame.json",
		                                          GameVerification.dump(2) + '\n');
	}
	const Json Capabilities = {{"sharedRuntimeSourceIncluded", true},
	                           {"authorEditorBuilt", true},
	                           {"typedBlueprintCallsBuilt", true},
	                           {"blueprintBehaviorsBuilt", !Request.LifecycleArtifact.is_null()},
	                           {"hostContentContractIncluded", bHasContent},
	                           {"authoring", SDKPlan::Authoring(Request)},
	                           {"hostFinalLinkVerified", bHostLinked},
	                           {"gameSdkRuntimeBuilt", bGameBuilt},
	                           {"runtimeBindingVerified", false}};
	const std::string Runtime = RuntimeModuleName;
	const std::string Client = "Source/" + Runtime + "/Private/" +
	                           fs::path(Request.ClientSource.at("relativePath").get<std::string>()).filename().string();
	Json Targets = Request.Targets;
	for (Json& Target : Targets)
	{
		Target.erase("generatedManifest");
	}
	const auto& Game = Request.Document.at("game");
	const auto ProjectId = Game.value("projectId", "");
	Json Manifest = {
	    {"format", "UMF.ModSdkBundle"},
	    {"schemaVersion", 0},
	    {"toolVersion", "0.1.0"},
	    {"sdkVersion", Request.Document.at("sdkVersion")},
	    {"gameProjectId",
	     ProjectId.empty() ? PortableNames::Fold(Game.at("projectName").get<std::string>()) : ProjectId},
	    {"pluginName", Plugin},
	    {"nativeNamespace", Request.Document.at("nativeNamespace")},
	    {"game", Request.Document.at("game")},
	    {"development", Request.bDevelopment},
	    {"inputFingerprint", Request.Fingerprint},
	    {"contractHash", Request.Contract.at("contractHash")},
	    {"projectionHash", Request.Contract.at("projectionHash")},
	    {"nativeABIHash", Request.Contract.at("nativeABIHash")},
	    {"editor", Request.Document.at("editor")},
	    {"sharedRuntime",
	     {{"module", Runtime}, {"clientSource", Client}, {"clientSourceHash", Request.ClientSource.at("contentHash")}}},
	    {"targets", Targets},
	    {"authoring", SDKPlan::Authoring(Request)},
	    {"capabilities", Capabilities},
	    {"files", BundleInventory::Inventory(Bundle)}};
	if (bHasContent)
	{
		Manifest["hostContentDigest"] = Request.HostContentArtifact.at("hostContentDigest");
		Manifest["hostContentSha256"] = Request.HostContentArtifact.at("contentHash");
	}
	if (Request.Publication != SDKPublication::Versioned)
	{
		Manifest["publication"] = "Current";
	}
	if (Request.Publication == SDKPublication::AuthorRelease)
	{
		Manifest["authorPackaging"] = true;
		Manifest.at("editor").erase("modules");
	}
	SDKBundle::VerifyHostContent(Bundle, Manifest);
	if (BeforePublish)
	{
		BeforePublish();
	}
	Mod::BuildTool::File::WriteFileAtomically(Bundle / "Manifest.json", Manifest.dump(2) + "\n");
	return Capabilities;
}
} // namespace Mod::SDKTool
