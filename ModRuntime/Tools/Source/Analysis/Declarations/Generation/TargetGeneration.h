// Copyright (c) 2026 Nelaric Contributors
/** @file TargetGeneration.h
 * @brief Generates host or SDK artifacts from one UHT target request.
 * @details Part of ModTool's declaration analysis.
 */
#pragma once

#include <filesystem>

namespace Mod::HeaderTool
{
namespace fs = std::filesystem;

/** @brief Publishes artifacts for a UBT target described by a v0 request.
 * @param RequestFile Request document. Relative paths resolve beside it.
 * @validation Checks the version, host compiler, purpose and path fields.
 * @throws std::exception for unreadable, malformed or incompatible inputs
 * and generation failures.
 */
void GenerateTargetArtifacts(const fs::path& RequestFile);
} // namespace Mod::HeaderTool
