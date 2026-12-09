// Copyright (c) 2026 Nelaric Contributors
/** @file BlueprintExports.h */
#pragma once

#include "Analysis/Declarations/Generation/GenerationModel.h"

namespace Mod::HeaderTool::BlueprintExports
{
void Merge(GenerationModel& Model, const fs::path& Snapshot);
} // namespace Mod::HeaderTool::BlueprintExports
