// Copyright (c) 2026 Nelaric Contributors
#include "HashCommand.h"

#include "Host/Files/Path.h"
#include "Common/Hash/Hash.h"

#include <filesystem>
#include <iostream>

namespace Mod::BuildTool
{
namespace fs = std::filesystem;

int HashCommand::HashInput(const CommandArguments& Command)
{
	const auto& Options = Command.Options;
	const fs::path Input = Path::PathFromUtf8(Options.at("--file"));
	std::cout << Hash::HashFile(Input) << '\n';
	return std::cout ? 0 : 1;
}
} // namespace Mod::BuildTool
