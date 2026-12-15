// Copyright (c) 2026 Nelaric Contributors
/** @file CommandLineParser.cpp
 * @brief Validates CLI tokens and converts argument values without performing I/O.
 */
#include "CommandLineParser.h"

#include "Host/Files/Path.h"

#include <algorithm>
#include <iterator>

namespace Mod::Tools
{
namespace
{
[[noreturn]] void SyntaxError(const Invocation& Scope, const std::string& Reason)
{
	std::string Name = "ModTool";
	if (Scope.Group)
	{
		Name += ' ';
		Name += Scope.Group->Name;
	}
	if (Scope.Command)
	{
		Name += ' ';
		Name += Scope.Command->Name;
	}
	throw CommandLineError(Name + ": syntax error: " + Reason + "\nRun '" + Name + " --help' for usage.");
}

std::string_view InvalidValueReason(const OptionDefinition& Option, std::string_view Value)
{
	if (Value.find('\0') != std::string_view::npos)
	{
		return "values must not contain NUL bytes";
	}
	switch (Option.Type)
	{
	case OptionType::Identifier:
		if (Value.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_") != Value.npos)
		{
			return "expected an Unreal identifier using letters, digits or underscores";
		}
		break;
	case OptionType::Commit:
		if (Value.size() != 40 || Value.find_first_not_of("0123456789abcdef") != Value.npos)
		{
			return "expected a 40-character lowercase hexadecimal commit ID";
		}
		break;
	case OptionType::Enumeration:
		if (std::ranges::find(Option.Choices, Value) == Option.Choices.end())
		{
			return "not one of the supported values";
		}
		break;
	case OptionType::Text:
	case OptionType::Path:
		break;
	}
	return {};
}
} // namespace

const ParsedOptions::Entry* ParsedOptions::Find(std::string_view Name) const
{
	const auto Value = std::ranges::find(Values, Name, &Entry::Name);
	return Value == Values.end() ? nullptr : &*Value;
}

std::string_view ParsedOptions::Text(const OptionDefinition& Option) const
{
	const auto* Value = Find(Option.Name);
	if (!Value)
	{
		throw std::logic_error("Command definition did not supply " + std::string(Option.Name) + '.');
	}
	return std::get<std::string_view>(Value->Value);
}

const std::filesystem::path* ParsedOptions::FindPath(const OptionDefinition& Option) const
{
	const auto* Value = Find(Option.Name);
	return Value ? &std::get<std::filesystem::path>(Value->Value) : nullptr;
}

const std::filesystem::path& ParsedOptions::Path(const OptionDefinition& Option) const
{
	const auto* Value = FindPath(Option);
	if (!Value)
	{
		throw std::logic_error("Command definition did not supply " + std::string(Option.Name) + '.');
	}
	return *Value;
}

std::vector<std::string> ParsedOptions::TextValues(const OptionDefinition& Option) const
{
	std::vector<std::string> Matches;
	for (const auto& Entry : Values)
	{
		if (Entry.Name == Option.Name)
		{
			Matches.emplace_back(std::get<std::string_view>(Entry.Value));
		}
	}
	return Matches;
}

Invocation CommandLineParser::Parse(std::span<const std::string> Arguments)
{
	Invocation Result{Invocation::Action::Help};
	// Consume selectors in scope order. Global switches can finish before any options are allocated or converted.
	while (!Arguments.empty())
	{
		const std::string_view Token = Arguments.front();
		const auto Global = std::ranges::find(GlobalOptions, Token, &GlobalOption::Name);
		if (Global != std::end(GlobalOptions))
		{
			if (Global->bApplicationOnly && Result.Group)
			{
				SyntaxError(Result, std::string(Token) + " is only available at application scope.");
			}
			if (Arguments.size() != 1)
			{
				SyntaxError(Result, std::string(Token) + " must be used by itself at this scope.");
			}
			Result.RequestedAction =
			    Global->Action == GlobalAction::Help ? Invocation::Action::Help : Invocation::Action::Version;
			return Result;
		}
		if (!Result.Group)
		{
			if (Token.starts_with('-'))
			{
				SyntaxError(Result, "unknown global option '" + std::string(Token) + "'.");
			}
			const auto Groups = CommandGroups();
			const auto Group = std::ranges::find(Groups, Token, &GroupDefinition::Name);
			if (Group == Groups.end())
			{
				SyntaxError(Result, "unknown command group '" + std::string(Token) + "'.");
			}
			Result.Group = &*Group;
		}
		else if (!Result.Command)
		{
			const auto Commands = Result.Group->Commands;
			const auto Command = std::ranges::find(Commands, Token, &CommandDefinition::Name);
			if (Command == Commands.end())
			{
				SyntaxError(Result, "unknown command '" + std::string(Token) + "'.");
			}
			Result.Command = &*Command;
		}
		else
		{
			break;
		}
		Arguments = Arguments.subspan(1);
	}
	if (!Result.Command)
	{
		return Result;
	}

	const auto Definitions = Result.Command->Options;
	auto& Options = Result.Options;
	Options.Values.reserve(Definitions.size());
	const auto StoreValue = [&](const OptionDefinition& Option, std::string_view Value)
	{
		if (const auto Reason = InvalidValueReason(Option, Value); !Reason.empty())
		{
			std::string Message = "invalid value '" + std::string(Value) + "' for " + std::string(Option.Name) + " (" +
			                      std::string(Reason) + ')';
			if (!Option.Choices.empty())
			{
				Message += ". Supported values:";
				for (const auto Choice : Option.Choices)
				{
					Message += ' ';
					Message += Choice;
				}
			}
			SyntaxError(Result, Message + '.');
		}
		if (Option.Type == OptionType::Path)
		{
			try
			{
				Options.Values.push_back({Option.Name, BuildTool::Path::PathFromUtf8(Value)});
			}
			catch (const std::filesystem::filesystem_error&)
			{
				SyntaxError(Result, "invalid UTF-8 path for " + std::string(Option.Name) + '.');
			}
			return;
		}
		Options.Values.push_back({Option.Name, Value});
	};

	for (std::size_t Index = 0; Index < Arguments.size(); ++Index)
	{
		const auto& Name = Arguments[Index];
		if (!Name.starts_with("--"))
		{
			SyntaxError(Result, "unexpected positional argument '" + Name + "'. Use a named option.");
		}
		const auto Option = std::ranges::find(Definitions, std::string_view(Name), &OptionDefinition::Name);
		if (Option == Definitions.end())
		{
			if (std::ranges::find(GlobalOptions, std::string_view(Name), &GlobalOption::Name) !=
			    std::end(GlobalOptions))
			{
				SyntaxError(Result, "global option " + Name + " cannot be combined with command options.");
			}
			SyntaxError(Result, "unknown option '" + Name + "'.");
		}
		if (!Option->bRepeatable && Options.Find(Name))
		{
			SyntaxError(Result, "duplicate option " + Name + '.');
		}
		++Index;
		if (Index >= Arguments.size() || Arguments[Index].empty() || Arguments[Index].starts_with("--"))
		{
			SyntaxError(Result, "missing value for " + Name + '.');
		}
		StoreValue(*Option, Arguments[Index]);
	}

	for (const auto& Option : Definitions)
	{
		if (Options.Find(Option.Name))
		{
			continue;
		}
		if (Option.bRequired)
		{
			SyntaxError(Result, "missing required option " + std::string(Option.Name) + '.');
		}
		if (!Option.DefaultValue.empty())
		{
			StoreValue(Option, Option.DefaultValue);
		}
	}
	Result.RequestedAction = Invocation::Action::Execute;
	return Result;
}
} // namespace Mod::Tools
