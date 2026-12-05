// Copyright (c) 2026 Nelaric Contributors
#include "BundleReuse.h"

#include "Common/Files/Path.h"
#include "ModSDKTool/src/Build/BuildProgress.h"
#include "ModSDKTool/src/Manifest/JsonDocument.h"

#include <nlohmann/json.hpp>
#include <stdexcept>

namespace Mod::SDKTool
{
using Json = nlohmann::json;

Json BundleReuse::ReuseBundle(const SDKRequest& Request)
{
	const Json Existing = JsonDocument::ReadJson(Request.Output / "Manifest.json");
	JsonDocument::RequireFormat(Existing, "UMF.ModSdkBundle", {1, 2, 3, 4, 5});
	if (Existing.at("sdkVersion") != Request.Document.at("sdkVersion") ||
	    Existing.at("pluginName") != Request.Document.at("pluginName"))
	{
		throw std::runtime_error("Refusing to replace an unrelated output directory.");
	}
	BuildProgress::ReportStage("UpToDate", "The published SDK version is available.");
	return {{"format", "UMF.SdkResult"},
	        {"schemaVersion", 1},
	        {"status", "UpToDate"},
	        {"bundle", Mod::BuildTool::Path::PathToUtf8(Request.Output)},
	        {"inputFingerprint", Existing.at("inputFingerprint")},
	        {"capabilities", Existing.at("capabilities")}};
}
} // namespace Mod::SDKTool
