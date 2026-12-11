// Copyright (c) 2026 Nelaric Contributors
/** @file AuthorToolchains.h
 * @brief Stages discovered compilers into the author SDK plugin.
 * @details Part of ModTool's SDK generation and packaging.
 */
#pragma once

#include "SDK/Packaging/SDKRequest.h"

namespace Mod::SDKTool
{
/** @brief Supplies the native compilers used by the copy-ready author SDK.
 * @param Request Inputs already selected for this operation.
 * @param Plugin Plugin supplied for the current operation.
 */
void StageAuthorToolchains(const SDKRequest& Request, const fs::path& Plugin);
} // namespace Mod::SDKTool
