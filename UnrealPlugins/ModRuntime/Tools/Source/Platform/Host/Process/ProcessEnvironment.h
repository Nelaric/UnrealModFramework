// Copyright (c) 2026 Nelaric Contributors
/** @file ProcessEnvironment.h
 * @brief Builds the environment inherited by a child process.
 * @details Part of ModTool's platform adapters.
 */
#pragma once

#include <map>
#include <string>

namespace Mod::BuildTool
{
/// Builds the environment inherited by a child process.
class ProcessEnvironment
{
public:
	/** @brief Captures the child environment before applying explicit context
	 * values.
	 * @return Map result for capture environment.
	 */
	static std::map<std::string, std::string> CaptureEnvironment();
	/** @brief Returns the key associated with the process environment.
	 * @param Name Name supplied for the current operation.
	 * @return Text result for key.
	 */
	static std::string Key(std::string Name);
};
} // namespace Mod::BuildTool
