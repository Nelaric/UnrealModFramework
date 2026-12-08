// Copyright (c) 2026 Nelaric Contributors
/** @file BehaviorStages.h */
#pragma once

#include "ModSDKTool/src/Manifest/JsonDocument.h"
#include "ModSDKTool/src/Manifest/PortableNames.h"

#include <map>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace Mod::SDKTool
{
/// Returns the public include name for an exported behavior.
inline std::string BehaviorHeaderName(std::string_view NativeName, bool bBlueprintProjection)
{
	return std::string(bBlueprintProjection ? NativeName : NativeName.substr(1)) + ".h";
}

/// Names the UE class exposed by a generated behavior header.
inline std::string EditorBehaviorClassName(std::string_view NativeName, std::string_view PublicHeader, bool bStandalone)
{
	PortableNames::Identifier(NativeName);
	return bStandalone ? "U" + std::string(PublicHeader.substr(0, PublicHeader.size() - 2)) + "ModBehavior"
	                   : "UModBehavior_" + std::string(NativeName);
}

/// Maps the UE behavior class names to their corresponding Native SDK types.
inline std::map<std::string, std::string> EditorBehaviorAliases(const nlohmann::json& Contract)
{
	if (Contract.value("nativeAuthoringVersion", 0) != 2)
	{
		return {};
	}
	std::map<std::string, std::string> Headers, Aliases;
	for (const auto& Type : Contract.at("types"))
	{
		const auto Name = JsonDocument::Text(Type, "nativeClass");
		Headers.emplace(Name, BehaviorHeaderName(Name, Type.contains("nativeBaseClass")));
	}
	if (const auto Channels = Contract.find("extensions"); Channels != Contract.end())
	{
		for (const auto& Channel : *Channels)
		{
			if (Channel.contains("nativeClass"))
			{
				const auto Name = JsonDocument::Text(Channel, "nativeClass");
				Headers.try_emplace(Name, BehaviorHeaderName(Name, false));
			}
		}
	}
	const bool bStandalone = Contract.value("blueprintBehaviorVersion", 0) >= 2;
	for (const auto& [Name, Header] : Headers)
	{
		const auto Alias = EditorBehaviorClassName(Name, Header, bStandalone);
		if (Alias != Name && (Headers.contains(Alias) || !Aliases.emplace(Alias, Name).second))
		{
			throw std::runtime_error("Colliding Native SDK behavior alias: " + Alias);
		}
	}
	return Aliases;
}

/// Public callback names and dispatcher stages shared by the two SDK projections.
inline std::vector<std::pair<std::string, std::string>> BehaviorStages(const nlohmann::json& Channel)
{
	const auto Member = JsonDocument::Text(Channel, "nativeMember");
	PortableNames::Identifier(Member);
	if (Channel.at("kind") == "Event")
	{
		return {{"Event_" + Member, "Event"}};
	}
	std::vector<std::pair<std::string, std::string>> Result;
	for (const std::string Stage : {"Pre", "On", "Post"})
	{
		if (Channel.value(PortableNames::Fold(Stage), false))
		{
			Result.emplace_back("Hook_" + Stage + Member, Stage);
		}
	}
	return Result;
}
} // namespace Mod::SDKTool
