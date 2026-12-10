// Copyright (c) 2026 Nelaric Contributors
/** @file AuthorToolchains.h */
#pragma once

#include "SDK/Packaging/SDKRequest.h"

namespace Mod::SDKTool
{
/// Supplies the native compilers used by the copy-ready author SDK.
void StageAuthorToolchains(const SDKRequest& Request, const fs::path& Plugin);
} // namespace Mod::SDKTool
