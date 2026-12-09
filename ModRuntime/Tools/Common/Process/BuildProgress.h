// Copyright (c) 2026 Nelaric Contributors
/** @file BuildProgress.h */
#pragma once

#include <cstddef>
#include <iostream>
#include <mutex>
#include <string>
#include <string_view>

namespace Mod::Tools
{
class BuildProgress
{
public:
	BuildProgress(std::string_view Tool, std::size_t Total) : Tool(Tool), Total(Total)
	{
	}

	/// Reports a started step without mixing progress into machine-readable stdout.
	void Advance(std::string_view Action)
	{
		const std::lock_guard Guard(Mutex);
		Write(Action);
	}

	/// Counts a step discovered while processing the inputs.
	void AdvanceAdditional(std::string_view Action)
	{
		const std::lock_guard Guard(Mutex);
		++Total;
		Write(Action);
	}

private:
	void Write(std::string_view Action)
	{
		std::string Line = "[" + std::to_string(++Current) + "/" + std::to_string(Total) + "] ";
		Line += Tool;
		Line += ' ';
		Line += Action;
		Line += '\n';
		std::cerr << Line;
	}

	std::mutex Mutex;
	std::string_view Tool;
	std::size_t Total;
	std::size_t Current = 0;
};
} // namespace Mod::Tools
