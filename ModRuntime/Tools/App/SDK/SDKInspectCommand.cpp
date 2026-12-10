// Copyright (c) 2026 Nelaric Contributors
#include "SDKInspectCommand.h"

#include "Host/Files/Path.h"
#include "SDK/Bundle/SDKBundle.h"
#include "App/SDK/CommandOptions.h"
#include "App/SDK/ResultOutput.h"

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
	if (!Output.empty() && Mod::BuildTool::Path::IsInside(Output, Bundle))
	{
		throw std::runtime_error("Inspection output must be outside the inspected bundle.");
	}
	return ResultOutput::ExecuteWithResult(Output, [&] { return SDKBundle::InspectSDK(Bundle); });
}
} // namespace Mod::SDKTool
