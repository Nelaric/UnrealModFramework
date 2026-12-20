// Copyright (c) 2026 Nelaric Contributors
/** @file HostContentContract.cpp
 * @brief Binds the host and SDK to shared serialization protocols.
 */
#include "HostContentContract.h"

#include "Common/Hash/Hash.h"
#include "Target/GameTarget.h"

#include <array>
#include <cstdint>
#include <limits>
#include <stdexcept>

namespace Mod::Tools
{
namespace
{
using Json = nlohmann::json;

Json SharedGameSchemas(const Json& Schemas)
{
	Json Shared = Json::object();
	for (const auto& [Path, Schema] : Schemas.items())
	{
		if (Schema.value("sharedGameType", false))
		{
			// Native metadata or platform text encodings can change
			// this diagnostic hash without changing the wire schema.
			auto Shape = Schema;
			Shape.erase("schemaHash");
			Shared[Path] = BuildTool::Hash::HashBytes(Shape.dump());
		}
	}
	return Shared;
}

void ValidateProfiles(const Json& Profiles)
{
	constexpr std::array Platforms{"Win64", "Linux", "Mac", "Android", "IOS"};
	if (Profiles.size() != Platforms.size())
	{
		throw std::runtime_error("The host content contract has unexpected game platforms.");
	}
	for (const auto* Platform : Platforms)
	{
		const auto& Profile = Profiles.at(Platform);
		const auto& Arch = Profile.at("architecture").get_ref<const std::string&>();
		if (!GameTarget::IsPortableTarget(Platform, Arch) ||
		    Profile.at("cookPlatform").get_ref<const std::string&>() != GameTarget::CookPlatform(Platform) ||
		    (Profile.contains("packageBackend") && Profile.at("packageBackend") != "Pak" &&
		     Profile.at("packageBackend") != "IoStore"))
		{
			throw std::runtime_error(std::string("Invalid game content profile for ") + Platform);
		}
	}
}

void ValidateVersions(const Json& Engine, const Json& Registered)
{
	for (const auto* Field : {"changelist", "compatibleChangelist", "packageFileUE4", "packageFileUE5",
	                          "licenseeVersion", "zenVersion", "assetRegistryVersion", "portableContentVersion"})
	{
		const auto& Version = Engine.at(Field);
		if (!Version.is_number_integer() || Version < 0 || Version > std::numeric_limits<std::uint32_t>::max())
		{
			throw std::runtime_error(std::string("Invalid engine content version ") + Field);
		}
	}
	if (Engine.at("portableContentVersion") != 1)
	{
		throw std::runtime_error("Unsupported portable content version.");
	}
	const auto& Required = Engine.at("customVersions");
	if (!Required.is_object() || Required.empty() || Engine.at("engineVersion").get_ref<const std::string&>().empty())
	{
		throw std::runtime_error("Missing engine or custom serialization versions.");
	}
	for (const auto& [Key, Version] : Registered.items())
	{
		if (Key.size() != 32 || Key.find_first_not_of("0123456789abcdef") != Key.npos || !Version.is_number_integer() ||
		    Version < std::numeric_limits<std::int32_t>::min() || Version > std::numeric_limits<std::int32_t>::max())
		{
			throw std::runtime_error("Invalid registered serialization version.");
		}
	}
	for (const auto& [Key, Version] : Required.items())
	{
		if (!Version.is_number_integer() || Registered.at(Key) != Version)
		{
			throw std::runtime_error("The required serialization version differs from the host registry.");
		}
	}
}
} // namespace

std::string HostContentDigest(const Json& Content)
{
	for (const auto* Section :
	     {"engineContract", "registeredCustomVersions", "serializationSchemas", "reflectionSchemas",
	      "scriptObjectCatalog", "assetClassCatalog", "hostAssetCatalog", "shaderTypeCatalog", "shaderPipelineCatalog",
	      "vertexFactoryCatalog", "shaderBindingSchemas", "platformProfiles"})
	{
		if (!Content.at(Section).is_object())
		{
			throw std::runtime_error(std::string("Invalid host content section ") + Section);
		}
	}
	const auto& Engine = Content.at("engineContract");
	if (Content.at("format") != "UMF.HostContentContract" || !Content.at("schemaVersion").is_number_integer() ||
	    Content.at("schemaVersion") != 1 || Content.at("projectName").get_ref<const std::string&>().empty() ||
	    Content.at("requiresRuntimeValidation") != true ||
	    !Content.at("scriptObjectCatalog").contains("/Script/CoreUObject"))
	{
		throw std::runtime_error("Incomplete or unsupported host content contract.");
	}
	BuildTool::Hash::RequireDigest(Content.at("apiContractHash").get_ref<const std::string&>(), "apiContractHash");
	ValidateVersions(Engine, Content.at("registeredCustomVersions"));
	ValidateProfiles(Content.at("platformProfiles"));
	// Editor-specific catalogs stay outside the shared identity.
	// Object keys are sorted. Property order remains significant.
	const Json Identity{{"format", Content.at("format")},
	                    {"schemaVersion", Content.at("schemaVersion")},
	                    {"projectName", Content.at("projectName")},
	                    {"apiContractHash", Content.at("apiContractHash")},
	                    {"engineContract", Engine},
	                    {"gameSchemas", SharedGameSchemas(Content.at("reflectionSchemas"))}};
	return BuildTool::Hash::HashBytes(Identity.dump());
}
} // namespace Mod::Tools
