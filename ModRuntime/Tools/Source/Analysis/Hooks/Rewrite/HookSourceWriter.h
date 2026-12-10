// Copyright (c) 2026 Nelaric Contributors
/** @file HookSourceWriter.h */
#pragma once

#include "Contracts/HookSource.h"

#include <filesystem>

namespace Mod::SourceTool
{
namespace HookSourceWriter
{
/**
 * @brief Analyzes sources in parallel and merges their results by module.
 * @param bValidateOnly Check bindings without producing rewritten code.
 */
std::vector<Tools::HookSourceResult> Analyze(const Tools::HookSourceRequest& Request, bool bValidateOnly);
/// Reads a versioned source request and writes its result JSON to stdout.
void Rewrite(const std::filesystem::path& RequestFile, bool bValidateOnly);
} // namespace HookSourceWriter
} // namespace Mod::SourceTool
