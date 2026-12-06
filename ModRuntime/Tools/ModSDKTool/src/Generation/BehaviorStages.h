// Copyright (c) 2026 Nelaric Contributors
/** @file BehaviorStages.h */
#pragma once

#include "ModSDKTool/src/Manifest/JsonDocument.h"
#include "ModSDKTool/src/Manifest/PortableNames.h"

#include <string>
#include <utility>
#include <vector>

namespace Mod::SDKTool
{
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
