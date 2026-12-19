// Copyright (c) 2026 Nelaric Contributors
#include "SDKBundle.h"

#include "Host/Files/Path.h"
#include "SDK/Editor/PluginSources.h"
#include "SDK/Manifest/JsonDocument.h"
#include "SDK/Manifest/SDKInputs.h"

#include <algorithm>
#include <filesystem>
#include <nlohmann/json.hpp>
#include <stdexcept>

namespace Mod::SDKTool
{
namespace fs = std::filesystem;
using Json = nlohmann::json;

void SDKBundle::VerifyHostContent(const fs::path& Directory, const Json& Manifest)
{
	using Mod::BuildTool::Path;
	const auto Relative =
	    Manifest.value("publication", "") == "Current"
	        ? fs::path(PluginSources::HostContentResource)
	        : fs::path("Plugins") / PluginSources::DevelopmentPluginName / PluginSources::HostContentResource;
	const auto Name = Path::PathToUtf8(Relative);
	const auto Resource = Path::ResolveGeneratedPath(Directory, Name);
	const bool bIncluded = Manifest.at("capabilities").value("hostContentContractIncluded", false);
	if (!bIncluded)
	{
		// Older SDKs and pure program bundles may have no content exporter.
		const bool bListed =
		    Manifest.contains("files") &&
		    std::ranges::any_of(Manifest.at("files"), [&](const Json& Entry) { return Entry.at("path") == Name; });
		if (bListed || Manifest.contains("hostContentDigest") || Manifest.contains("hostContentSha256") ||
		    fs::exists(Path::FileSystemPath(Resource)))
		{
			throw std::runtime_error("Undeclared host content contract in the SDK.");
		}
		return;
	}
	const auto Hash = JsonDocument::Text(Manifest, "hostContentSha256");
	const auto& Files = Manifest.at("files");
	bool bFound = false;
	for (const auto& Entry : Files)
	{
		if (Entry.at("path") == Name)
		{
			if (bFound || Entry.at("contentHash") != Hash)
			{
				throw std::runtime_error("Duplicate or mismatched host content contract in the SDK inventory.");
			}
			bFound = true;
		}
	}
	if (!Files.is_array() || !bFound)
	{
		throw std::runtime_error("Missing host content contract in the SDK inventory.");
	}
	SDKInputs::ReadHostContent(Resource, Hash, JsonDocument::Text(Manifest, "hostContentDigest"),
	                           JsonDocument::Text(Manifest.at("game"), "projectName"),
	                           JsonDocument::Text(Manifest, "contractHash"));
}

Json SDKBundle::InspectSDK(const fs::path& Directory)
{
	using namespace Mod::BuildTool;
	const fs::path Root = fs::canonical(Path::FileSystemPath(Directory));
	const Json Manifest = JsonDocument::ReadJson(Root / "Manifest.json");
	JsonDocument::RequireFormat(Manifest, "UMF.ModSdkBundle");
	VerifyHostContent(Root, Manifest);
	return {{"format", "UMF.SdkInspection"},
	        {"schemaVersion", 0},
	        {"valid", true},
	        {"bundle", Mod::BuildTool::Path::PathToUtf8(Root)},
	        {"sdkVersion", Manifest.at("sdkVersion")},
	        {"inputFingerprint", Manifest.at("inputFingerprint")},
	        {"capabilities", Manifest.at("capabilities")}};
}
} // namespace Mod::SDKTool
