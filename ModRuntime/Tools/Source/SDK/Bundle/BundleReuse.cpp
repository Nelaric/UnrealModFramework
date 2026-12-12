// Copyright (c) 2026 Nelaric Contributors
#include "BundleReuse.h"

#include "Host/Files/Path.h"
#include "SDK/Bundle/SDKBundle.h"
#include "SDK/Packaging/BuildProgress.h"
#include "SDK/Manifest/JsonDocument.h"
#include "SDK/Manifest/SDKPlan.h"

#include <nlohmann/json.hpp>
#include <stdexcept>

namespace Mod::SDKTool
{
using Json = nlohmann::json;

Json BundleReuse::ReuseBundle(const SDKRequest& Request)
{
	const Json Existing = JsonDocument::ReadJson(Request.Output / "Manifest.json");
	JsonDocument::RequireFormat(Existing, "UMF.ModSdkBundle");
	if (Existing.at("sdkVersion") != Request.Document.at("sdkVersion") ||
	    Existing.at("pluginName") != Request.Document.at("pluginName"))
	{
		throw std::runtime_error("Refusing to replace an unrelated output directory.");
	}
	// Only API-only bundles predate the explicit program field. Missing
	// fields must never remove an expected execution or content capability.
	const bool bProgramMatches = Existing.contains("wasmProgram")
	                                 ? Existing.at("wasmProgram") == SDKPlan::WasmProgram(Request)
	                                 : !Request.Contract.contains("wasm") && Request.HostContentArtifact.is_null() &&
	                                       !Existing.at("capabilities").value("wasmSdkGenerated", false);
	if (!bProgramMatches || Existing.at("inputFingerprint") != Request.Fingerprint)
	{
		throw std::runtime_error("The published SDK uses different inputs or a different WASM contract. "
		                         "Publish a new SDK version.");
	}
	const bool bHasContent = !Request.HostContentArtifact.is_null();
	if (Existing.contains("hostContentDigest") != bHasContent ||
	    (bHasContent && (Existing.at("hostContentDigest") != Request.HostContentArtifact.at("hostContentDigest") ||
	                     Existing.at("hostContentSha256") != Request.HostContentArtifact.at("contentHash"))))
	{
		throw std::runtime_error("The published SDK does not match the host content contract.");
	}
	SDKBundle::VerifyHostContent(Request.Output, Existing);
	BuildProgress::ReportStage("UpToDate", "The published SDK version is available.");
	return {{"format", "UMF.SdkResult"},
	        {"schemaVersion", 0},
	        {"status", "UpToDate"},
	        {"bundle", Mod::BuildTool::Path::PathToUtf8(Request.Output)},
	        {"inputFingerprint", Existing.at("inputFingerprint")},
	        {"capabilities", Existing.at("capabilities")}};
}
} // namespace Mod::SDKTool
