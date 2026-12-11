// Copyright (c) 2026 Nelaric Contributors
/** @file PendingMacro.h
 * @brief Tracks a marker while its argument list is being read.
 * @details Part of ModTool's declaration analysis.
 */
#pragma once

#include "Analysis/Declarations/Scan/Token.h"

#include <cstddef>

namespace Mod::HeaderTool
{
/// Tracks the tokens and source positions of an unfinished invocation.
struct PendingMacro
{
	/// Records the token selected for the pending macro.
	Detail::Token Token;
	/// Records the arguments begin selected for the pending macro.
	std::size_t ArgumentsBegin = 0;
	/// Nesting depth tracked while the pending macro is active.
	std::size_t Depth = 0;
};
} // namespace Mod::HeaderTool
