// Copyright (c) 2026 Nelaric Contributors
/** @file BuildProgress.h
 * @brief Shares progress reporting across native build workflows.
 * @details Part of ModTool's shared native utilities.
 */
#pragma once

#include <cstddef>
#include <iostream>
#include <mutex>
#include <string>
#include <string_view>

namespace Mod::Tools
{
/// Shares progress reporting across native build workflows.
class BuildProgress
{
public:
	/** @brief Initializes a build progress for ModTool's shared native utilities.
	 * @param Tool Tool supplied for the current operation.
	 * @param Total Total supplied for the current operation.
	 */
	BuildProgress(std::string_view Tool, std::size_t Total) : Tool(Tool), Total(Total)
	{
	}

	/** @brief Reports a started step on the diagnostics stream.
	 * @param Action Action supplied for the current operation.
	 */
	void Advance(std::string_view Action)
	{
		const std::lock_guard Guard(Mutex);
		Write(Action);
	}

	/** @brief Counts a step discovered while processing the inputs.
	 * @param Action Action supplied for the current operation.
	 */
	void AdvanceAdditional(std::string_view Action)
	{
		const std::lock_guard Guard(Mutex);
		++Total;
		Write(Action);
	}

private:
	/** @brief Writes the action used by the build progress.
	 * @param Action Action supplied for the current operation.
	 */
	void Write(std::string_view Action)
	{
		std::string Line = "[" + std::to_string(++Current) + "/" + std::to_string(Total) + "] ";
		Line += Tool;
		Line += ' ';
		Line += Action;
		Line += '\n';
		std::cerr << Line;
	}

	/// Records the mutex selected for the build progress.
	std::mutex Mutex;
	/// Records the tool selected for the build progress.
	std::string_view Tool;
	/// Records the total selected for the build progress.
	std::size_t Total;
	/// Work units completed when this progress event was emitted.
	std::size_t Current = 0;
};
} // namespace Mod::Tools
