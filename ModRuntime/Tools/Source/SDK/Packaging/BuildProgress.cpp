// Copyright (c) 2026 Nelaric Contributors
#include "BuildProgress.h"

#include <iostream>
#include <string_view>

namespace Mod::SDKTool
{
void BuildProgress::ReportStage(std::string_view Stage, std::string_view Message)
{
	std::cerr << "ModTool sdk [" << Stage << "] " << Message << '\n';
}
} // namespace Mod::SDKTool
