// Copyright (c) 2026 Nelaric Contributors
#include "CommandLine.h"

#include "Common/Files/Path.h"
#include "ModSourceTool/src/Analysis/HookSourceWriter.h"
#include "ModSourceTool/src/Cli/HostLinkHeader.h"

#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace Mod::SourceTool
{
int CommandLine::PrintHelp()
{
	std::cout << R"(Usage:
  ModSourceTool generate-host-link <owner-module> <output-header>
  ModSourceTool rewrite-hooks <HookSourceRequest.json>
  ModSourceTool validate-hooks <HookSourceRequest.json>
  ModSourceTool --help | --version

generate-host-link writes the Win64 x64 MSVC header that retains an MHT host archive.
rewrite-hooks reports the rewritten game translation units using their real compiler commands.
)";
	return std::cout ? 0 : 1;
}

int CommandLine::RunHostLinkCommand(const std::vector<std::string>& Arguments)
{
	if (Arguments.size() < 4 || Arguments[2].empty() || Arguments[3].empty())
	{
		throw std::runtime_error("Usage: ModSourceTool generate-host-link <owner-module> <output-header>");
	}
	HostLinkHeader::GenerateHostLink(Arguments[2], Arguments[3], std::span(Arguments).subspan(4));
	return 0;
}

int CommandLine::RunCommandLine(const std::vector<std::string>& Arguments)
{
	if (Arguments.size() <= 1 || (Arguments.size() == 2 && (Arguments[1] == "--help" || Arguments[1] == "-h")))
	{
		return PrintHelp();
	}
	if (Arguments.size() == 2 && Arguments[1] == "--version")
	{
		std::cout << "ModSourceTool 0.1.0\n";
		return std::cout ? 0 : 1;
	}
	if (Arguments[1] == "generate-host-link")
	{
		return RunHostLinkCommand(Arguments);
	}
	if ((Arguments[1] == "rewrite-hooks" || Arguments[1] == "validate-hooks") && Arguments.size() == 3)
	{
		HookSourceWriter::Rewrite(Mod::BuildTool::Path::PathFromUtf8(Arguments[2]), Arguments[1] == "validate-hooks");
		return std::cout ? 0 : 1;
	}
	throw std::runtime_error("Unknown command or invalid arguments. Use --help.");
}
} // namespace Mod::SourceTool
