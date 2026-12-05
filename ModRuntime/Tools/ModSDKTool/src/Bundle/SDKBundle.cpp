// Copyright (c) 2026 Nelaric Contributors
#include "SDKBundle.h"

#include "Common/Files/Path.h"
#include "Common/Hash/Hash.h"
#include "ModSDKTool/src/Build/SDKRequest.h"
#include "ModSDKTool/src/Bundle/BundleInventory.h"
#include "ModSDKTool/src/Editor/PluginSources.h"
#include "ModSDKTool/src/Manifest/ContractSchema.h"
#include "ModSDKTool/src/Manifest/JsonDocument.h"

#include <algorithm>
#include <filesystem>
#include <nlohmann/json.hpp>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>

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
	const int Version = Manifest.at("schemaVersion").get<int>();
	const bool bSinglePlugin = Version >= 5 && Manifest.value("publication", "") == "Current";
	const auto Plugin = Manifest.value("pluginName", "");
	const std::string SDKPrefix = bSinglePlugin ? "" : "Plugins/" + Plugin + "/";
	const Json& Files = Manifest.at("files");
	if (!Files.is_array() || Files.empty() || Files.size() > 100000)
	{
		throw std::runtime_error("Bundle file inventory is empty or oversized.");
	}
	Mod::BuildTool::Hash::RequireDigest(JsonDocument::Text(Manifest, "inputFingerprint"), "inputFingerprint");
	std::set<std::string> Seen;
	for (const Json& File : Files)
	{
		const std::string Relative = JsonDocument::Text(File, "path");
		if (bSinglePlugin && fs::path(Relative).extension() == ".uplugin" && Relative != Plugin + ".uplugin")
		{
			throw std::runtime_error("The Editor SDK must contain a single plugin descriptor at its root.");
		}
		const fs::path Path = Mod::BuildTool::Path::ResolveGeneratedPath(Root, Relative);
		Mod::BuildTool::Hash::RequireDigest(JsonDocument::Text(File, "contentHash"), "file.contentHash");
		if (Path == Root / "Manifest.json" || !Seen.insert(Relative).second ||
		    Mod::BuildTool::Hash::HashFile(Path) != JsonDocument::Text(File, "contentHash"))
		{
			throw std::runtime_error("Bundle hash mismatch, self-reference, or duplicate file: " + Relative);
		}
	}
	if (BundleInventory::Inventory(Root) != Files)
	{
		throw std::runtime_error("Bundle inventory does not exactly match the published files.");
	}
	if (Version >= 3)
	{
		const std::string Runtime = Version >= 5 ? RuntimeModuleName : Plugin + "Runtime";
		const auto& Shared = Manifest.at("sharedRuntime");
		const auto Source = JsonDocument::Text(Shared, "clientSource");
		const auto Digest = JsonDocument::Text(Shared, "clientSourceHash");
		Hash::RequireDigest(Digest, "sharedRuntime.clientSourceHash");
		if (Shared.at("module") != Runtime || !Source.starts_with("Source/" + Runtime + "/Private/") ||
		    !Source.ends_with(".modclient.cpp"))
		{
			throw std::runtime_error("Invalid shared Runtime source declaration.");
		}
		std::vector<std::string> Prefixes{SDKPrefix};
		if (!bSinglePlugin)
		{
			Prefixes.push_back("Host/Plugins/" + Plugin + "/");
		}
		for (const auto& Prefix : Prefixes)
		{
			const auto Descriptor =
			    JsonDocument::ReadJson(Path::ResolveGeneratedPath(Root, Prefix + Plugin + ".uplugin"));
			const auto& Modules = Descriptor.at("Modules");
			if (Descriptor.at("UMFSharedRuntimeModule") != Runtime ||
			    std::count_if(Modules.begin(), Modules.end(), [&](const Json& Module)
			                  { return Module.at("Name") == Runtime && Module.at("Type") == "Runtime"; }) != 1 ||
			    Hash::HashFile(Path::ResolveGeneratedPath(Root, Prefix + Source)) != Digest)
			{
				throw std::runtime_error("Published shared Runtime module or Client source mismatch: " + Prefix +
				                         Plugin);
			}
			if (bSinglePlugin && std::count_if(Modules.begin(), Modules.end(),
			                                   [](const Json& Module) {
				                                   return Module.at("Name") == PluginSources::DevelopmentModuleName &&
				                                          Module.at("Type") == "Editor";
			                                   }) != 1)
			{
				throw std::runtime_error("The Editor SDK plugin is missing its development editor module.");
			}
		}
	}
	const Json Contract = JsonDocument::ReadJson(ContractFile(Root));
	JsonDocument::RequireFormat(Contract, "UMF.SdkContract", {1, 2, 3});
	if (Contract.contains("errorHeader"))
	{
		const auto Path = JsonDocument::Text(Contract, "errorHeader");
		const auto NativeHeader = Mod::BuildTool::Path::ResolveGeneratedPath(Root, "Native/Include/" + Path);
		const auto PluginHeader =
		    Mod::BuildTool::Path::ResolveGeneratedPath(Root, SDKPrefix + "Source/ThirdParty/ModClient/Include/" + Path);
		if (Mod::BuildTool::Hash::HashFile(NativeHeader) != Mod::BuildTool::Hash::HashFile(PluginHeader))
		{
			throw std::runtime_error("The bundle and SDK plugin need the same public error header.");
		}
	}
	if (Contract.contains("modLifecycle"))
	{
		const Json& Lifecycle = Contract.at("modLifecycle");
		const std::string Resource = JsonDocument::Text(Lifecycle, "resource");
		const std::string Digest = JsonDocument::Text(Lifecycle, "resourceHash");
		if (Mod::BuildTool::Hash::HashFile(Mod::BuildTool::Path::ResolveGeneratedPath(Root, Resource)) != Digest ||
		    (!bSinglePlugin && Hash::HashFile(Path::ResolveGeneratedPath(Root, SDKPrefix + Resource)) != Digest))
		{
			throw std::runtime_error("The SDK lifecycle export does not match the contract.");
		}
		std::vector<const char*> Headers{"ModInstance.h", "ModInstanceSubSystem.h"};
		if (Lifecycle.value("schemaVersion", 0) == 2)
		{
			Headers.push_back("ModExtensionLibrary.h");
		}
		for (const char* Header : Headers)
		{
			if (!fs::is_regular_file(Path::FileSystemPath(
			        Path::ResolveGeneratedPath(Root, SDKPrefix + "Source/ModLoader/Public/" + Header))))
			{
				throw std::runtime_error(std::string("Missing generated SDK lifecycle header: ") + Header);
			}
		}
	}
	if (Contract.contains("connectionDescriptor"))
	{
		const std::string Relative = JsonDocument::Text(Contract, "connectionDescriptor");
		const fs::path Descriptor = Mod::BuildTool::Path::ResolveGeneratedPath(Root, Relative);
		const Json Connection = JsonDocument::ReadJson(Descriptor);
		ContractSchema::RequireClientABIFormat(Connection);
		if ((!bSinglePlugin &&
		     Hash::HashFile(Descriptor) != Hash::HashFile(Path::ResolveGeneratedPath(Root, SDKPrefix + Relative))) ||
		    Connection.value("errorCodeEncodingVersion", 1) != Contract.value("errorCodeEncodingVersion", 1))
		{
			throw std::runtime_error("The bundle and SDK plugin need the same native connection descriptor.");
		}
		for (const char* Key : {"contractHash", "projectionHash", "nativeABIHash"})
		{
			const Json& ContractValue = Contract.at(ContractSchema::ContractIdentityKey(Contract, Key));
			if (Connection.at(ContractSchema::ContractIdentityKey(Connection, Key)) != ContractValue ||
			    Manifest.at(ContractSchema::ContractIdentityKey(Manifest, Key)) != ContractValue)
			{
				throw std::runtime_error(std::string("Published connection identity mismatch: ") + Key);
			}
		}
	}
	return {{"format", "UMF.SdkInspection"},
	        {"schemaVersion", 2},
	        {"valid", true},
	        {"bundle", Mod::BuildTool::Path::PathToUtf8(Root)},
	        {"sdkVersion", Manifest.at("sdkVersion")},
	        {"inputFingerprint", Manifest.at("inputFingerprint")},
	        {"capabilities", Manifest.at("capabilities")}};
}
} // namespace Mod::SDKTool
