// Copyright (c) 2026 Nelaric Contributors
/** @file RedirectReader.h
 * @brief Reads the configured declaration redirects.
 * @details Part of ModTool's declaration analysis.
 */
#pragma once

#include "Analysis/Declarations/Metadata/RedirectFunctionName.h"

#include <nlohmann/json.hpp>
#include <string>
#include <string_view>

namespace Mod::HeaderTool
{
using Json = nlohmann::json;

/// Decodes UE function redirects and their diagnostic locations.
class RedirectReader
{
public:
	/** @brief Handles redirect name for the redirect reader.
	 * @param Name Name supplied for the current operation.
	 * @return Redirect function name result for redirect name.
	 */
	static RedirectFunctionName RedirectName(const Json& Name);
	/** @brief Handles redirect location for the redirect reader.
	 * @param Location Location supplied for the current operation.
	 * @return Text result for redirect location.
	 */
	static std::string RedirectLocation(std::string_view Location);
};
} // namespace Mod::HeaderTool
