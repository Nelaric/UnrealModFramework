// Copyright (c) 2026 Nelaric Contributors
#include "SDKPlan.h"
#include "SDK/Generation/NativeSDKWriter.h"
#include "JsonDocument.h"

#include "Host/Files/Path.h"
#include "Common/Hash/Hash.h"

namespace Mod::SDKTool
{
namespace fs = std::filesystem;
using Json = nlohmann::json;

Json SDKPlan::Authoring(const SDKRequest& Request)
{
	Json Result = Json::object();
	for (const auto& [Id, Registration] : Request.Authoring.items())
	{
		Result[Id] = {{"executorVersion", 1},
		              {"sdkCallVersion", 1},
		              {"resources", "Resources/Authoring/" + JsonDocument::Text(Registration, "key")}};
	}
	DescribeNativeSDK(Request, Result);
	return Result;
}

std::string SDKPlan::FingerprintPlan(const SDKRequest& Request)
{
	const Json Identity = {{"request", Request.Document},
	                       {"contract", Request.Contract},
	                       {"inputs", Request.Inputs},
	                       {"authoring", Request.Authoring},
	                       {"targets", Request.Targets}};
	return Mod::BuildTool::Hash::HashBytes(Identity.dump());
}

Json SDKPlan::MakeSDKPlan(const SDKRequest& Request)
{
	Json Stages = {"GenerateSdk", "BuildSdkPlugin"};
	if (Request.Publication == SDKPublication::Versioned)
	{
		Stages.push_back("BuildDevelopmentPlugin");
	}
	if (Request.Publication == SDKPublication::AuthorRelease && !Request.Authoring.empty())
	{
		Stages.push_back("PrepareAuthorTools");
	}
	Stages.push_back("Publish");
	return {{"format", "UMF.SdkPlan"},
	        {"schemaVersion", 0},
	        {"status", "Planned"},
	        {"sdkVersion", Request.Document.at("sdkVersion")},
	        {"pluginName", Request.Document.at("pluginName")},
	        {"nativeNamespace", Request.Document.at("nativeNamespace")},
	        {"game", Request.Document.at("game")},
	        {"development", Request.bDevelopment},
	        {"inputFingerprint", Request.Fingerprint},
	        {"outputDirectory", Mod::BuildTool::Path::PathToUtf8(Request.Output)},
	        {"editor", Request.Document.at("editor")},
	        {"contract", Request.Contract},
	        {"targets", Request.Targets},
	        {"authoring", Authoring(Request)},
	        {"publicHeaders", Request.Headers},
	        {"connectionDescriptor", Request.ConnectionArtifact},
	        {"hostFinalLinkVerified", false},
	        {"runtimeBindingVerified", false},
	        {"stages", Stages}};
}
} // namespace Mod::SDKTool
