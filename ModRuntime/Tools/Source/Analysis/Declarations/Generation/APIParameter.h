// Copyright (c) 2026 Nelaric Contributors
/** @file APIParameter.h
 * @brief Represents an API parameter in the generation model.
 * @details Part of ModTool's declaration analysis.
 */
#pragma once

#include "Analysis/Declarations/Generation/APIType.h"

#include <string>

namespace Mod::HeaderTool
{
/// A named exported argument with its resolved host and public type.
struct APIParameter
{
	/// Name by which this record is identified in declaration generation.
	std::string Name;
	/// Stores the API type used by the API parameter.
	APIType Type;
};
} // namespace Mod::HeaderTool
