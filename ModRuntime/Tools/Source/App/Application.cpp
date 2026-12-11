// Copyright (c) 2026 Nelaric Contributors
#include "Application.h"

#include "App/Header/CommandLine.h"
#include "App/HostBuild/CommandLine.h"
#include "App/SDK/CommandLine.h"
#include "App/SDK/ResultOutput.h"
#include "App/Source/CommandLine.h"
#include "Command.h"
#include "Host/Files/Path.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <exception>
#include <iostream>
#include <string_view>

namespace Mod::Tools
{
namespace
{
/// Writes the unified tool's usage and command groups to stdout.
class HelpCommand final : public ICommand
{
public:
	int Invoke(const std::vector<std::string>&) const override
	{
		std::cout << "Usage: ModTool <header|source|build|sdk> <command>\n"
		             "       ModTool --help | --version\n"
		             "Use ModTool <group> --help for group commands.\n";
		return 0;
	}
};

/// Writes the unified tool's version to stdout.
class VersionCommand final : public ICommand
{
public:
	int Invoke(const std::vector<std::string>&) const override
	{
		std::cout << "ModTool 0.1.0\n";
		return 0;
	}
};

struct ToolGroup
{
	std::string_view Group;
	std::string_view Name;
	std::string_view Executable;
	std::string_view ShortExecutable;
	const ICommand& Command;
};

const auto& ToolGroups()
{
	static const HeaderTool::CommandLine Header{};
	static const SourceTool::CommandLine Source{};
	static const BuildTool::CommandLine Build{};
	static const SDKTool::CommandLine SDK{};
	static const std::array Groups{ToolGroup{"header", "ModHeaderTool", "modheadertool", "mht", Header},
	                               ToolGroup{"source", "ModSourceTool", "modsourcetool", "mst", Source},
	                               ToolGroup{"build", "ModBuildTool", "modbuildtool", "mbt", Build},
	                               ToolGroup{"sdk", "ModSDKTool", "modsdktool", "mdt", SDK}};
	return Groups;
}

int Invoke(const ToolGroup& Group, const std::vector<std::string>& Arguments)
{
	try
	{
		return Group.Command.Invoke(Arguments);
	}
	catch (const std::exception& Error)
	{
		if (Group.Group == "sdk")
		{
			return SDKTool::ResultOutput::ReportFailure(Error);
		}
		std::cerr << Group.Name << ": error: " << Error.what() << '\n';
		return 1;
	}
}
} // namespace

int Application::Run(const std::vector<std::string>& Arguments)
{
	const HelpCommand Help{};
	const VersionCommand Version{};
	if (Arguments.empty())
	{
		return Help.Invoke(Arguments);
	}
	auto Executable = BuildTool::Path::PathToUtf8(BuildTool::Path::PathFromUtf8(Arguments.front()).stem());
	std::ranges::transform(Executable, Executable.begin(),
	                       [](unsigned char Character) { return static_cast<char>(std::tolower(Character)); });
	const auto& Groups = ToolGroups();
	// Legacy filenames already specify the group. Pass their command line through
	// so UBT can invoke the unified implementation without an extra argument.
	const auto Legacy =
	    std::ranges::find_if(Groups, [&](const ToolGroup& Group)
	                         { return Group.Executable == Executable || Group.ShortExecutable == Executable; });
	if (Legacy != Groups.end())
	{
		return Invoke(*Legacy, Arguments);
	}
	if (Arguments.size() == 1 || Arguments[1] == "--help")
	{
		return Help.Invoke(Arguments);
	}
	if (Arguments[1] == "--version")
	{
		return Version.Invoke(Arguments);
	}
	const auto Group = std::ranges::find(Groups, Arguments[1], &ToolGroup::Group);
	if (Group == Groups.end())
	{
		std::cerr << "ModTool: error: unknown command group " << Arguments[1] << '\n';
		return 1;
	}
	// COMPAT: Group parsers retain their original argv contract. Replace
	// argv[0] with the legacy name and remove the group selector.
	std::vector<std::string> Forwarded{std::string(Group->Name)};
	Forwarded.insert(Forwarded.end(), Arguments.begin() + 2, Arguments.end());
	return Invoke(*Group, Forwarded);
}
} // namespace Mod::Tools
