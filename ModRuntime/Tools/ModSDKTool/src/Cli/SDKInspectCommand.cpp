// Copyright (c) 2026 Nelaric Contributors
#include "SDKInspectCommand.h"

#include "ModSDKTool/src/Build/PathRelations.h"
#include "ModSDKTool/src/Bundle/SDKBundle.h"
#include "ModSDKTool/src/Cli/CommandOptions.h"
#include "ModSDKTool/src/Cli/ResultOutput.h"

#include <filesystem>
#include <map>
#include <stdexcept>
#include <string>

namespace Mod::SDKTool
{
namespace fs = std::filesystem;
using Options = std::map<std::string, std::string>;

int SDKInspectCommand::InspectSDKCommand(const Options& Options)
{
	const auto Output = CommandOptions::ResultPath(Options);
	const auto Bundle = fs::canonical(CommandOptions::OptionPath(Options, "--bundle"));
	if (!Output.empty() && PathRelations::IsInside(Output, Bundle))
	{
		throw std::runtime_error("Inspection output must be outside the inspected bundle.");
	}
	return ResultOutput::ExecuteWithResult(Output, [&] { return SDKBundle::InspectSDK(Bundle); });
}
} // namespace Mod::SDKTool
