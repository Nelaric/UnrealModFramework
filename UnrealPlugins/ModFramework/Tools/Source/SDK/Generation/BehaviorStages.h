// Copyright (c) 2026 Nelaric Contributors
/** @file BehaviorStages.h
 * @brief Maps Blueprint extension behavior to supported dispatch stages.
 * @details Part of ModTool's SDK generation and packaging.
 */
#pragma once

#include "Common/Hash/Hash.h"
#include "SDK/Manifest/JsonDocument.h"
#include "SDK/Manifest/PortableNames.h"

#include <map>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace Mod::SDKTool
{
/** @brief Name shared by the reflected payload and its typed Hook adapters.
 * @param Channel Published Hook signature including its payload layout.
 * @return Stable struct name shared by both SDK projections.
 */
inline std::string NativeHookPayload(const nlohmann::json& Channel)
{
	return "FModHookPayload_" + Mod::BuildTool::Hash::HashBytes(JsonDocument::Text(Channel, "id")).substr(0, 16);
}

/** @brief Project integer widths without a Blueprint pin onto a wider
 * integer. Preserve uint64 bits in int64.
 * @param Type Scalar type published by the native Hook.
 * @return The Blueprint pin type used for the supplied scalar.
 */
inline std::string BlueprintScalar(const std::string& Type)
{
	if (Type == "int8" || Type == "int16" || Type == "uint16")
	{
		return "int32";
	}
	return Type == "uint32" || Type == "uint64" ? "int64" : Type;
}

/** @brief Enumerate the exact wire layout including the reserved byte for a
 * void return.
 * @param Channel Published Hook signature including its payload layout.
 * @return Ordered argument fields and the result slot.
 */
inline std::vector<std::pair<std::string, std::string>> NativeHookFields(const nlohmann::json& Channel)
{
	const auto& Payload = Channel.at("payload");
	std::vector<std::pair<std::string, std::string>> Fields;
	for (const auto& Arg : Payload.at("arguments"))
	{
		Fields.emplace_back("Arg" + std::to_string(Fields.size()), Arg.get<std::string>());
	}
	const auto Result = JsonDocument::Text(Payload, "result");
	Fields.emplace_back(Result == "void" ? "Reserved" : "Result", Result == "void" ? "uint8" : Result);
	return Fields;
}

/** @brief Returns the public include name for an exported behavior.
 * @param NativeName Native name supplied for the current operation.
 * @param bBlueprintProjection Whether to apply the blueprint projection
 * behavior.
 * @return Text result for behavior header name.
 */
inline std::string BehaviorHeaderName(std::string_view NativeName, bool bBlueprintProjection)
{
	return std::string(bBlueprintProjection ? NativeName : NativeName.substr(1)) + ".h";
}

/** @brief Names the UE class exposed by a generated behavior header.
 * @param PublicHeader Generated public header name.
 * @return Text result for editor behavior class name.
 */
inline std::string EditorBehaviorClassName(std::string_view PublicHeader)
{
	return "U" + std::string(PublicHeader.substr(0, PublicHeader.size() - 2)) + "ModBehavior";
}

/** @brief Maps the UE behavior class names to their corresponding Native SDK
 * types.
 * @param Contract Contract supplied for the current operation.
 * @return Map result for editor behavior aliases.
 */
inline std::map<std::string, std::string> EditorBehaviorAliases(const nlohmann::json& Contract)
{
	if (Contract.value("nativeAuthoringVersion", -1) != 1)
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
	for (const auto& [Name, Header] : Headers)
	{
		const auto Alias = EditorBehaviorClassName(Header);
		if (Alias != Name && (Headers.contains(Alias) || !Aliases.emplace(Alias, Name).second))
		{
			throw std::runtime_error("Colliding Native SDK behavior alias: " + Alias);
		}
	}
	return Aliases;
}

/** @brief Maps public callback names to dispatcher stages for both SDK
 * projections.
 * @param Channel Channel supplied for the current operation.
 * @return The behavior stages selected for author SDK generation.
 */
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
