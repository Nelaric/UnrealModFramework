// Copyright (c) 2026 Nelaric Contributors
#include "CommandLine.h"

#include "App/SDK/EditorBuildCommand.h"
#include "App/SDK/SDKBuildCommands.h"
#include "App/SDK/SDKInspectCommand.h"

#include <algorithm>
#include <cstddef>
#include <initializer_list>
#include <iostream>
#include <iterator>
#include <map>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace Mod::SDKTool
{
using Options = std::map<std::string, std::string>;

int CommandLine::PrintHelp()
{
	std::cout << R"(ModSDKTool 0.1.0 - build a game-specific authoring SDK

Usage:
  ModSDKTool plan
  ModSDKTool build
  ModSDKTool build-development --engine <path> --project <project.uproject>
  ModSDKTool build-author-sdk --engine <path> --project <project.uproject>
  ModSDKTool build-development-from-contract --task <active Editor Task.json>
  ModSDKTool publish-game-release --bundle <directory> --link <host-link.json>
                                  --registry <AssetRegistry.bin> --stage-project <directory> --support <Support.json> --sdk <directory>
  ModSDKTool build-editor --package <directory>
                          --dotnet <host> --automation-tool <AutomationTool.dll>
                          --editor-modules <UnrealEditor.modules>
                          --architecture <x64|arm64> --mbt <ModBuildTool>
  ModSDKTool inspect --bundle <directory> [--output <inspection.json>]
  ModSDKTool --help | --version

Run plan and build from the directory containing the game's .uproject.
The tool reads optional Config/ModSDK.json and UBT's generated SDK artifacts.
Contracts must contain complete, resolved projections.

The SDK adapter supports player object getters and typed instance methods,
including world-scoped host Blueprint APIs with scalar parameters and results.
IDs, names, types and native symbols come from the contract.

plan validates the requested UBT generations and shared Runtime inputs.
build calls UE AutomationTool, builds the SDK and independent developer
plugin, verifies their artifacts, then publishes a versioned bundle.
build-editor generates and packages the authoring plugin for the installed Editor.
Game integration compiles the shared Runtime and verifies final host bindings.

Progress and child diagnostics use stderr; the final JSON uses stdout or
--output. Exit codes: 0 success, 1 input/build failure, 130 cancelled.
)";
	return std::cout ? 0 : 1;
}

struct CommandLine::Command
{
	std::string_view Name;
	std::initializer_list<std::string_view> Required;
	int (*Execute)(const Options&);
	bool bAcceptsOutput = true;
};

const CommandLine::Command& CommandLine::FindCommand(const std::string& Name)
{
	static const Command Commands[] = {
	    {"plan", {}, SDKBuildCommands::PlanSDKCommand, false},
	    {"build", {}, SDKBuildCommands::BuildSDKCommand, false},
	    {"build-development-from-contract", {"--task"}, SDKBuildCommands::BuildEditorDevelopmentCommand, false},
	    {"build-development", {"--engine", "--project"}, SDKBuildCommands::BuildDevelopmentCommand, false},
	    {"build-author-sdk", {"--engine", "--project"}, SDKBuildCommands::BuildAuthorCommand, false},
	    {"publish-game-release",
	     {"--bundle", "--link", "--registry", "--stage-project", "--support", "--sdk"},
	     SDKBuildCommands::PublishReleaseCommand,
	     false},
	    {"inspect", {"--bundle"}, SDKInspectCommand::InspectSDKCommand},
	    {"build-editor",
	     {"--architecture", "--automation-tool", "--dotnet", "--editor-modules", "--mbt", "--package"},
	     EditorBuildCommand::BuildEditorCommand,
	     false},
	};

	const auto Command = std::ranges::find(Commands, std::string_view(Name), &Command::Name);
	if (Command == std::end(Commands))
	{
		throw std::runtime_error("Unknown command '" + Name + "'. Use --help.");
	}
	return *Command;
}

Options CommandLine::ParseOptions(const std::vector<std::string>& Arguments, const Command& Command)
{
	Options Options;
	for (std::size_t Index = 2; Index < Arguments.size(); ++Index)
	{
		std::string Key = Arguments[Index];
		// COMPAT: Preserve the published alias before duplicate checking.
		if (Command.Name == "publish-game-release" && Key == "--kit")
		{
			Key = "--sdk";
		}
		const bool bRequired = std::ranges::find(Command.Required, std::string_view(Key)) != Command.Required.end();
		if ((!bRequired && (Key != "--output" || !Command.bAcceptsOutput)) || Options.contains(Key) ||
		    Index + 1 == Arguments.size() || Arguments[Index + 1].empty() || Arguments[Index + 1].starts_with("--"))
		{
			throw std::runtime_error("Unknown, duplicate, or missing-value option: " + Key);
		}
		Options.emplace(Key, Arguments[++Index]);
	}
	for (const auto Key : Command.Required)
	{
		if (!Options.contains(std::string(Key)))
		{
			throw std::runtime_error("Required option: " + std::string(Key));
		}
	}
	return Options;
}

int CommandLine::RunCommandLine(const std::vector<std::string>& Arguments)
{
	if (Arguments.size() == 1 || (Arguments.size() == 2 && (Arguments[1] == "--help" || Arguments[1] == "-h")))
	{
		return PrintHelp();
	}
	if (Arguments.size() == 2 && Arguments[1] == "--version")
	{
		std::cout << "ModSDKTool 0.1.0\n";
		return 0;
	}
	const auto& Command = FindCommand(Arguments.at(1));
	return Command.Execute(ParseOptions(Arguments, Command));
}
} // namespace Mod::SDKTool
