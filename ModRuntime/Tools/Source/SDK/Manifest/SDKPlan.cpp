// Copyright (c) 2026 Nelaric Contributors
#include "SDKPlan.h"

#include "Host/Files/Path.h"
#include "Common/Hash/Hash.h"
#include "SDK/Editor/AuthorToolchains.h"

namespace Mod::SDKTool
{
namespace fs = std::filesystem;
using Json = nlohmann::json;

Json SDKPlan::WasmProgram(const SDKRequest& Request)
{
	if (!Request.HasWasmAuthoring())
	{
		return nullptr;
	}
	const auto& Wasm = Request.Contract.at("wasm");
	return {{"target", Wasm.at("target")},
	        {"abiVersion", Wasm.at("version")},
	        {"module", Wasm.at("module")},
	        {"language", "C++20"},
	        {"toolchainLayout", AuthorToolchainLayout},
	        {"headers", "Native/Include/SDK/Public"},
	        {"typeRegistry", "Native/Include/SDK/Public/ModWasmTypes.json"}};
}

std::string SDKPlan::FingerprintPlan(const SDKRequest& Request)
{
	const Json Identity = {{"request", Request.Document},
	                       {"contract", Request.Contract},
	                       {"inputs", Request.Inputs},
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
	if (Request.Publication == SDKPublication::AuthorRelease && Request.HasWasmAuthoring())
	{
		Stages.push_back("PrepareWasmTools");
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
	        {"wasmProgram", WasmProgram(Request)},
	        {"publicHeaders", Request.Headers},
	        {"connectionDescriptor", Request.ConnectionArtifact},
	        {"hostFinalLinkVerified", false},
	        {"runtimeBindingVerified", false},
	        {"stages", Stages}};
}
} // namespace Mod::SDKTool
