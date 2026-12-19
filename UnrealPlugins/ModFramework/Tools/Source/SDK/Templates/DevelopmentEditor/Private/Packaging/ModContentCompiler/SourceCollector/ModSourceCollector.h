// Copyright (c) 2026 Nelaric Contributors
/** @file ModSourceCollector.h
 * @brief Captures the complete migrated source inventory for L0.
 */
#pragma once

#include "ModPortableContent.h"

/// Author-side collection after namespace migration.
namespace Mod::Editor
{
struct FProjectModStage;

/** @brief Freezes all staged packages and resolves virtual payloads.
 * @param Stage Completed migration, including external packages.
 * @param Deadline Absolute time limit in FPlatformTime seconds.
 * @param Files Receives the sorted, self-contained inventory on success.
 * @param Error First diagnostic on failure.
 * @pre Called on the game thread with the stage held exclusively.
 * @validation Checks physical confinement, size limits and completeness.
 * Delegates package layouts to ModContent::CollectVirtualPayloads.
 * @failure Leaves Files unchanged.
 * @return Whether all payloads were captured before the deadline.
 */
bool CollectSourceContent(const FProjectModStage& Stage, double Deadline, TArray<ModContent::FSourceFile>& Files,
                          FString& Error);
} // namespace Mod::Editor
