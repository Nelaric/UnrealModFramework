// Copyright (c) 2026 Nelaric Contributors
/** @file HookSourceWriter.h
 * @brief Builds source replacements for matched Hook declarations.
 * @details Part of ModTool's Hook analysis.
 */
#pragma once

#include "Contracts/HookSource.h"

#include <filesystem>

namespace Mod::SourceTool
{
/// Renders C++ source replacements for matched Hook sites.
namespace HookSourceWriter
{
/**
 * @brief Analyzes sources in parallel and merges their results by module.
 * @param bValidateOnly Check bindings without producing rewritten code.
 * @param Request Inputs already selected for this operation.
 * @return The analyze selected for Hook source analysis.
 */
std::vector<Tools::HookSourceResult> Analyze(const Tools::HookSourceRequest& Request, bool bValidateOnly);
/** @brief Reads a versioned source request and writes its result JSON to
 * stdout.
 * @param RequestFile Location used for the request.
 * @param bValidateOnly Whether to analyze the inputs without emitting
 * replacements.
 */
void Rewrite(const std::filesystem::path& RequestFile, bool bValidateOnly);
} // namespace HookSourceWriter
} // namespace Mod::SourceTool
