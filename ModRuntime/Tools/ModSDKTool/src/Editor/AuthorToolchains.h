// Copyright (c) 2026 Nelaric Contributors
#pragma once

#include "ModSDKTool/src/Build/SDKRequest.h"

namespace Mod::SDKTool
{
/// Supplies the native compilers used by the copy-ready author SDK.
void StageAuthorToolchains(const SDKRequest& Request, const fs::path& Plugin);
} // namespace Mod::SDKTool
