// Copyright (c) 2026 Nelaric Contributors
/** @file CommandHelp.cpp
 * @brief Formats scoped usage and option descriptions from the command definitions.
 */
#include "CommandDefinition.h"

#include <ostream>

namespace Mod::Tools
{
namespace
{
std::string_view ValueType(OptionType Type)
{
	switch (Type)
	{
	case OptionType::Text:
		return "text";
	case OptionType::Path:
		return "path";
	case OptionType::Identifier:
		return "identifier";
	case OptionType::Commit:
		return "commit ID";
	case OptionType::Enumeration:
		return "enum";
	}
	return {};
}

void WriteValueLabel(std::ostream& Output, const OptionDefinition& Option)
{
	if (Option.Choices.empty())
	{
		Output << '<' << ValueType(Option.Type) << '>';
		return;
	}
	Output << '<' << Option.Choices.front();
	for (const auto Choice : Option.Choices.subspan(1))
	{
		Output << '|' << Choice;
	}
	Output << '>';
}

void WriteGlobalOptions(std::ostream& Output, bool bApplicationScope)
{
	Output << "\nGlobal options\n";
	for (const auto& Option : GlobalOptions)
	{
		if (bApplicationScope || !Option.bApplicationOnly)
		{
			Output << "  " << Option.Name << "  " << Option.Description << '\n';
		}
	}
}
} // namespace

void WriteCommandHelp(std::ostream& Output, const GroupDefinition* Group, const CommandDefinition* Command)
{
	if (!Group)
	{
		Output << "Usage: ModTool <group> <command> [options]\n\nCommand groups\n";
		for (const auto& Item : CommandGroups())
		{
			Output << "  " << Item.Name << "  " << Item.Description << '\n';
		}
		WriteGlobalOptions(Output, true);
		Output << "\nRun 'ModTool <group> --help' for its commands.\n";
		return;
	}
	if (!Command)
	{
		Output << Group->Description << "\n\nUsage: ModTool " << Group->Name << " <command> [options]\n\nCommands\n";
		for (const auto& Item : Group->Commands)
		{
			if (Item.Visibility == CommandVisibility::Public)
			{
				Output << "  " << Item.Name << "  " << Item.Description << '\n';
			}
		}
		WriteGlobalOptions(Output, false);
		Output << "\nRun 'ModTool " << Group->Name << " <command> --help' for its options.\n";
		return;
	}

	Output << Command->Description << '\n';
	if (Command->Visibility == CommandVisibility::Internal)
	{
		Output << "Internal integration command.\n";
	}
	Output << "\nUsage: ModTool " << Group->Name << ' ' << Command->Name;
	for (const auto& Option : Command->Options)
	{
		Output << (Option.bRequired ? " " : " [") << Option.Name << ' ';
		WriteValueLabel(Output, Option);
		if (!Option.bRequired)
		{
			Output << ']';
		}
		if (Option.bRepeatable)
		{
			Output << " [" << Option.Name << ' ';
			WriteValueLabel(Output, Option);
			Output << "]...";
		}
	}
	Output << "\n\nOptions\n";
	for (const auto& Option : Command->Options)
	{
		Output << "  " << Option.Name << ' ';
		WriteValueLabel(Output, Option);
		Output << " (" << ValueType(Option.Type) << (Option.bRequired ? ", required" : ", optional");
		if (Option.bRepeatable)
		{
			Output << ", repeatable";
		}
		if (!Option.DefaultValue.empty())
		{
			Output << ", default " << Option.DefaultValue;
		}
		Output << ")\n      " << Option.Description << '\n';
	}
	WriteGlobalOptions(Output, false);
}
} // namespace Mod::Tools
