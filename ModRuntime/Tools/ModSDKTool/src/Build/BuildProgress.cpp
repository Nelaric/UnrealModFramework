// Copyright (c) 2026 Nelaric Contributors
#include "BuildProgress.h"

#include <iostream>
#include <string_view>

namespace Mod::SdkTool
{
void BuildProgress::ReportStage(std::string_view Stage, std::string_view Message)
{
	std::cerr << "ModSDKTool [" << Stage << "] " << Message << '\n';
}
} // namespace Mod::SdkTool
