// Copyright (c) 2026 Nelaric Contributors
/** @file HookSourceWriter.h */
#pragma once

#include "Contracts/HookSource.h"

#include <filesystem>

namespace Mod::SourceTool
{
namespace HookSourceWriter
{
std::vector<Tools::HookSourceResult> Analyze(const Tools::HookSourceRequest& Request, bool bValidateOnly);
void Rewrite(const std::filesystem::path& RequestFile, bool bValidateOnly);
} // namespace HookSourceWriter
} // namespace Mod::SourceTool
