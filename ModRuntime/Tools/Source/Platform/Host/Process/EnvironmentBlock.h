// Copyright (c) 2026 Nelaric Contributors
/** @file EnvironmentBlock.h
 * @brief Encodes the environment for a native child process.
 * @details Part of ModTool's platform adapters.
 */
#pragma once

#include <map>
#include <string>
#include <vector>

namespace Mod::BuildTool
{
#ifdef _WIN32
/// Encodes the environment for a native child process.
class EnvironmentBlock
{
public:
	/** @brief Encodes a complete Windows child environment.
	 * @param Overrides UTF-8 names and values for the replacement block.
	 * @return Ordered wide strings with the two terminating nulls.
	 */
	static std::vector<wchar_t> MakeEnvironment(const std::map<std::string, std::string>& Overrides);
};
#endif
} // namespace Mod::BuildTool
