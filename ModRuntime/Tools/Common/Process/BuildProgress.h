// Copyright (c) 2026 Nelaric Contributors
/** @file BuildProgress.h */
#pragma once

#include <cstddef>
#include <iostream>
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
		++Current;
		Report(Action);
	}

	/// Reports work in the current step without advancing the counter.
	void Report(std::string_view Action) const
	{
		std::string Line = "[" + std::to_string(Current) + "/" + std::to_string(Total) + "] ";
		Line += Tool;
		Line += ' ';
		Line += Action;
		Line += '\n';
		std::cerr << Line;
	}

private:
	std::string_view Tool;
	std::size_t Total;
	std::size_t Current = 0;
};
} // namespace Mod::Tools
