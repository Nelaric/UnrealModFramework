// Copyright (c) 2026 Nelaric Contributors
/** @file MetadataName.h
 * @brief Represents a name in the declaration metadata schema.
 * @details Part of ModTool's declaration analysis.
 */
#pragma once

#include <string_view>

namespace Mod::HeaderTool
{
/// Represents a name in the declaration metadata schema.
class MetadataName
{
public:
	/** @brief Checks whether a name can be emitted as a compatible C++/UE
	 * function.
	 * @param Name Name supplied for the current operation.
	 * @return True when the compatible function name condition holds.
	 */
	static bool IsCompatibleFunctionName(std::string_view Name);
};
} // namespace Mod::HeaderTool
