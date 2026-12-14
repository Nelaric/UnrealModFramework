// Copyright (c) 2026 Nelaric Contributors
/** @file EngineHeader.h
 * @brief Identifies engine-owned headers during declaration analysis.
 * @details Part of ModTool's declaration analysis.
 */
#pragma once

#include <string>

namespace Mod::HeaderTool
{
/// Describes an engine type's include spelling and declaration context.
struct EngineHeader
{
	/// Module whose inputs or declarations are being processed.
	std::string Module;
	/// Records the include selected for the engine header.
	std::string Include;
};
} // namespace Mod::HeaderTool
