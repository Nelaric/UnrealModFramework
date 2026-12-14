// Copyright (c) 2026 Nelaric Contributors
#include "SDKBundle.h"

#include "Host/Files/Path.h"
#include "SDK/Manifest/JsonDocument.h"

#include <filesystem>
#include <nlohmann/json.hpp>

namespace Mod::SDKTool
{
namespace fs = std::filesystem;
using Json = nlohmann::json;

Json SDKBundle::InspectSDK(const fs::path& Directory)
{
	using namespace Mod::BuildTool;
	const fs::path Root = fs::canonical(Path::FileSystemPath(Directory));
	const Json Manifest = JsonDocument::ReadJson(Root / "Manifest.json");
	JsonDocument::RequireFormat(Manifest, "UMF.ModSdkBundle");
	return {{"format", "UMF.SdkInspection"},
	        {"schemaVersion", 0},
	        {"valid", true},
	        {"bundle", Mod::BuildTool::Path::PathToUtf8(Root)},
	        {"sdkVersion", Manifest.at("sdkVersion")},
	        {"inputFingerprint", Manifest.at("inputFingerprint")},
	        {"capabilities", Manifest.at("capabilities")}};
}
} // namespace Mod::SDKTool
