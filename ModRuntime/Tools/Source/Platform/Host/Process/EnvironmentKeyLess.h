// Copyright (c) 2026 Nelaric Contributors
/** @file EnvironmentKeyLess.h
 * @brief Compares environment keys using the host's conventions.
 * @details Part of ModTool's platform adapters.
 */
#pragma once

#include <string>

namespace Mod::BuildTool
{
#ifdef _WIN32
/// Orders Windows environment names with case-insensitive comparison.
struct EnvironmentKeyLess
{
	/** @brief Applies the callable operation defined by the environment key less.
	 * @param Left Left operand of the comparison or composition.
	 * @param Right Right operand of the comparison or composition.
	 * @return Whether the environment key less accepted the requested operation.
	 */
	bool operator()(const std::wstring& Left, const std::wstring& Right) const;
};
#endif
} // namespace Mod::BuildTool
