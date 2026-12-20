// Copyright (c) 2026 Nelaric Contributors
// The standalone tools run before UE starts. Only project SDK fields are read here.
#include "GameModConfig.h"

#include "Host/Files/File.h"
#include "Host/Files/Path.h"

#include <algorithm>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>

namespace Mod::Tools::GameModConfig
{
namespace fs = std::filesystem;
namespace
{
std::string_view Trim(std::string_view Text)
{
	const auto First = Text.find_first_not_of(" \t\r");
	const auto Last = Text.find_last_not_of(" \t\r");
	return First == Text.npos ? std::string_view{} : Text.substr(First, Last - First + 1);
}

bool SameName(std::string_view Left, std::string_view Right)
{
	const auto Fold = [](char C) { return C >= 'A' && C <= 'Z' ? C + ('a' - 'A') : C; };
	return std::ranges::equal(Left, Right, {}, Fold, Fold);
}

std::string_view SDKField(std::string_view Name)
{
	for (const auto Field : {"pluginName", "sdkVersion", "nativeNamespace", "bEnableCrossPlatformMod"})
	{
		if (SameName(Name, Field))
		{
			return Field;
		}
	}
	throw std::runtime_error("Config/DefaultGameMod.ini [ModSDK] accepts PluginName, SDKVersion, NativeNamespace and "
	                         "bEnableCrossPlatformMod.");
}
} // namespace

fs::path FileFor(const fs::path& Project)
{
	return Project.parent_path() / "Config/DefaultGameMod.ini";
}

nlohmann::json ReadSDK(const fs::path& File)
{
	auto Settings = nlohmann::json::object();
	if (!fs::exists(BuildTool::Path::FileSystemPath(File)))
	{
		return Settings;
	}

	auto Text = BuildTool::File::ReadFile(File);
	if (Text.starts_with("\xef\xbb\xbf"))
	{
		Text.erase(0, 3);
	}
	std::istringstream Input(std::move(Text));
	bool bInSDK = false;
	std::string Line;
	while (std::getline(Input, Line))
	{
		const auto Entry = Trim(Line);
		if (Entry.starts_with('[') && Entry.ends_with(']'))
		{
			bInSDK = SameName(Trim(Entry.substr(1, Entry.size() - 2)), "ModSDK");
			continue;
		}
		if (!bInSDK || Entry.empty() || Entry.starts_with(';') || Entry.starts_with('#') || Entry.starts_with("//"))
		{
			continue;
		}

		const auto Equals = Entry.find('=');
		const auto Key = Trim(Entry.substr(0, Equals));
		if (Key.starts_with('!'))
		{
			Settings.erase(std::string(SDKField(Trim(Key.substr(1)))));
			continue;
		}
		if (Equals == Entry.npos)
		{
			throw std::runtime_error("Expected Key=Value in Config/DefaultGameMod.ini [ModSDK].");
		}
		auto Value = Trim(Entry.substr(Equals + 1));
		if (Value.size() >= 2 && Value.front() == '"' && Value.back() == '"')
		{
			Value = Value.substr(1, Value.size() - 2);
		}
		const std::string Field(SDKField(Key));
		if (Field == "bEnableCrossPlatformMod")
		{
			const bool bEnabled = SameName(Value, "true") || Value == "1";
			if (!bEnabled && !SameName(Value, "false") && Value != "0")
			{
				throw std::runtime_error("ModSDK.bEnableCrossPlatformMod must be a boolean.");
			}
			Settings[Field] = bEnabled;
		}
		else
		{
			Settings[Field] = std::string(Value);
		}
	}
	return Settings;
}
} // namespace Mod::Tools::GameModConfig
