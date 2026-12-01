// Copyright (c) 2026 Nelaric Contributors
#include "ProjectDescriptor.h"

#include "Common/Files/File.h"
#include "Common/Files/Path.h"

#include <algorithm>
#include <stdexcept>
#include <string>
#include <string_view>

namespace Mod::Tools
{
namespace fs = std::filesystem;
using BuildTool::Path;
using Json = nlohmann::json;

namespace
{
// UE accepts a comma after a value before a closing bracket or brace.
std::string WithoutTrailingCommas(std::string Text)
{
	constexpr std::string_view Whitespace = " \t\r\n";
	bool bInString = false;
	for (std::size_t Index = 0; Index < Text.size(); ++Index)
	{
		const char Character = Text[Index];
		if (bInString && Character == '\\')
		{
			++Index;
		}
		else if (Character == '"')
		{
			bInString = !bInString;
		}
		else if (!bInString && Character == ',' && Index > 0)
		{
			const auto Next = Text.find_first_not_of(Whitespace, Index + 1);
			const auto Previous = Text.find_last_not_of(Whitespace, Index - 1);
			if (Next != Text.npos && (Text[Next] == ']' || Text[Next] == '}') && Previous != Text.npos &&
			    std::string_view("{[:,").find(Text[Previous]) == std::string_view::npos)
			{
				Text[Index] = ' ';
			}
		}
	}
	return Text;
}

std::string_view ProjectField(std::string_view Name)
{
	const auto Lower = [](char Character)
	{ return Character >= 'A' && Character <= 'Z' ? static_cast<char>(Character + ('a' - 'A')) : Character; };
	for (const std::string_view Field : {"AdditionalPluginDirectories", "Modules", "Plugins"})
	{
		if (std::ranges::equal(Name, Field, {}, Lower, Lower))
		{
			return Field;
		}
	}
	return Name;
}
} // namespace

Json ProjectDescriptor::Read(const fs::path& Project)
{
	const auto Document = nlohmann::ordered_json::parse(WithoutTrailingCommas(BuildTool::File::ReadFile(Project)));
	if (!Document.is_object())
	{
		throw std::runtime_error("Expected a UE project descriptor object: " + Path::PathToUtf8(Project));
	}
	Json Result = Json::object();
	for (const auto& [Name, Value] : Document.items())
	{
		Result[ProjectField(Name)] = Json(Value);
	}
	return Result;
}

std::vector<fs::path> ProjectDescriptor::AdditionalPluginRoots(const fs::path& Project, const Json& Descriptor)
{
	std::vector<fs::path> Roots;
	const auto Directories = Descriptor.find("AdditionalPluginDirectories");
	if (Directories == Descriptor.end() || !Directories->is_array() ||
	    !std::ranges::all_of(*Directories, [](const Json& Value) { return Value.is_string(); }))
	{
		return Roots;
	}
	for (const auto& Directory : *Directories)
	{
		const auto& Text = Directory.get_ref<const std::string&>();
		const auto Root = Path::ResolvePath(Project.parent_path(), Text.empty() ? "." : Text);
		if (std::ranges::find(Roots, Root) == Roots.end())
		{
			Roots.push_back(Root);
		}
	}
	return Roots;
}
} // namespace Mod::Tools
