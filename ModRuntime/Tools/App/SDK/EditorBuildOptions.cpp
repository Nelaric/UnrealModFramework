// Copyright (c) 2026 Nelaric Contributors
#include "EditorBuildOptions.h"

#include "App/SDK/CommandOptions.h"
#include "SDK/Manifest/JsonDocument.h"
#include "Unreal/UnrealHost.h"

#include <filesystem>
#include <map>
#include <stdexcept>
#include <string>

namespace Mod::SDKTool
{
namespace fs = std::filesystem;
using Options = std::map<std::string, std::string>;

EditorBuild EditorBuildOptions::ReadEditorBuild(const Options& Options)
{
	const std::string& Architecture = Options.at("--architecture");
	if (Architecture != "x64" && Architecture != "arm64")
	{
		throw std::runtime_error("--architecture must be x64 or arm64.");
	}
	return {
	    .Dotnet = fs::canonical(CommandOptions::OptionPath(Options, "--dotnet")),
	    .AutomationTool = fs::canonical(CommandOptions::OptionPath(Options, "--automation-tool")),
	    .MBT = fs::canonical(CommandOptions::OptionPath(Options, "--mbt")),
	    .Platform = Tools::UnrealHost::Platform,
	    .Architecture = Architecture,
	    .BuildId = JsonDocument::Text(JsonDocument::ReadJson(CommandOptions::OptionPath(Options, "--editor-modules")),
	                                  "BuildId"),
	};
}
} // namespace Mod::SDKTool
