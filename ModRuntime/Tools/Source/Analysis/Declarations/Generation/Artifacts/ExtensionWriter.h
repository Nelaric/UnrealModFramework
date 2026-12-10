// Copyright (c) 2026 Nelaric Contributors
/** @file ExtensionWriter.h
 * @brief Renders the generated extension registration sources.
 * @details Part of ModTool's declaration analysis.
 */
#pragma once

#include <map>
#include <string>

namespace Mod::HeaderTool
{
struct GenerationModel;

/** @brief Renders extension dispatch and binding sources into the output
 * batch.
 * @param Model Model supplied for the current operation.
 * @param Files Files supplied for the current operation.
 */
void WriteExtensions(const GenerationModel& Model, std::map<std::string, std::string>& Files);
} // namespace Mod::HeaderTool
