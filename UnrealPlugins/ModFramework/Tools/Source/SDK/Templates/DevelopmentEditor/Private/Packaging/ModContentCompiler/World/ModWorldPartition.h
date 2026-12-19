// Copyright (c) 2026 Nelaric Contributors
/** @file ModWorldPartition.h
 * @brief Materializes cell worlds inside the isolated author process.
 */
#pragma once

#include "CoreMinimal.h"
#include "UObject/StrongObjectPtr.h"

class UWorld;
class UWorldPartition;

/// Maps migrated World Partition sources to runtime streaming cells.
namespace Mod::Editor::WorldCompilation
{
struct FPersistentCellPlan;

/// One generated streaming package and the actor sources assigned to it.
struct FCellWorld
{
	/// Keeps the generated world alive until its entire graph is captured.
	TStrongObjectPtr<UWorld> World;
	/// Sorted source inventory paths consumed by this cell.
	TArray<FString> Sources;
};

/** @brief Builds the partition runtime hash and creates its cell worlds.
 * @param Partition Initialized partition of the migrated source map.
 * @param Root GUID-derived mount root including both slashes.
 * @param Sources External source files owned by the world.
 * @param Cells Receives the generated worlds.
 * @param Persistent Receives cells whose actors stay in the map.
 * @param Deadline Absolute platform clock deadline in seconds.
 * @param Error Receives the first diagnostic on failure.
 * @pre The caller must flush the generated streaming state on exit.
 * @return False when a cell cannot be represented without asset loss.
 * @failure Discard all temporary package instances on failure.
 */
bool GenerateCells(UWorldPartition& Partition, const FString& Root, TConstArrayView<FString> Sources,
                   TArray<FCellWorld>& Cells, FPersistentCellPlan& Persistent, double Deadline, FString& Error);
} // namespace Mod::Editor::WorldCompilation
