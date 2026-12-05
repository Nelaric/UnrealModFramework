// Copyright (c) 2026 Nelaric Contributors
#include "SDKBundle.h"

#include "Common/Files/Path.h"
#include "ModSDKTool/src/Manifest/JsonDocument.h"

#include <filesystem>
#include <nlohmann/json.hpp>

namespace Mod::SDKTool
{
namespace fs = std::filesystem;
using Json = nlohmann::json;

fs::path SDKBundle::ContractFile(const fs::path& Directory)
{
	const auto Contract = Directory / "Contract";
	const auto Current = Contract / "SDKContract.json";
	const auto Legacy = Contract / "SdkContract.json";
	return !fs::exists(Mod::BuildTool::Path::FileSystemPath(Current)) &&
	               fs::is_regular_file(Mod::BuildTool::Path::FileSystemPath(Legacy))
	           ? Legacy
	           : Current;
}

Json SDKBundle::InspectSDK(const fs::path& Directory)
{
	using namespace Mod::BuildTool;
	const fs::path Root = fs::canonical(Path::FileSystemPath(Directory));
	const Json Manifest = JsonDocument::ReadJson(Root / "Manifest.json");
	JsonDocument::RequireFormat(Manifest, "UMF.ModSdkBundle", {1, 2, 3, 4, 5});
	return {{"format", "UMF.SdkInspection"},
	        {"schemaVersion", 2},
	        {"valid", true},
	        {"bundle", Mod::BuildTool::Path::PathToUtf8(Root)},
	        {"sdkVersion", Manifest.at("sdkVersion")},
	        {"inputFingerprint", Manifest.at("inputFingerprint")},
	        {"capabilities", Manifest.at("capabilities")}};
}
} // namespace Mod::SDKTool
