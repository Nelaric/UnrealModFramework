// Copyright (c) 2026 Nelaric Contributors
/** @file ModStaticMeshLighting.h
 * @brief Captures portable surface frames and sparse distance samples.
 */
#pragma once

#include "CoreMinimal.h"

class UStaticMesh;
class FStaticMeshRenderData;

/// Author-side collection of optional static mesh lighting data.
namespace Mod::Editor::StaticMeshCompiler
{
/** @brief Waits for pending mesh lighting work before reading its results.
 * @param Mesh Loaded asset with completed geometry.
 * @pre Call on the game thread.
 */
void FinishMeshLighting(UStaticMesh& Mesh);

/** @brief Writes available lighting cards and distance levels.
 * @param Data Resolved editor geometry.
 * @param Ar Output slot archive independent of local paths and bulk
 * offsets.
 * @param Error Receives the first failure diagnostic.
 * @return False if referenced data is missing or the slot budget is
 * exceeded.
 */
bool GatherMeshLighting(const FStaticMeshRenderData& Data, FArchive& Ar, FString& Error);
} // namespace Mod::Editor::StaticMeshCompiler
