// Copyright (c) 2026 Nelaric Contributors
/** @file APIParameter.h */
#pragma once

#include "Analysis/Declarations/Generation/APIType.h"

#include <string>

namespace Mod::HeaderTool
{
/// A named exported argument with its resolved host and public type.
struct APIParameter
{
	std::string Name;
	APIType Type;
};
} // namespace Mod::HeaderTool
