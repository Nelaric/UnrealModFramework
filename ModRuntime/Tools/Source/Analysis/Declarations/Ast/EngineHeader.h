// Copyright (c) 2026 Nelaric Contributors
/** @file EngineHeader.h */
#pragma once

#include <string>

namespace Mod::HeaderTool
{
/// Describes an engine type's include spelling and declaration context.
struct EngineHeader
{
	std::string Module;
	std::string Include;
};
} // namespace Mod::HeaderTool
