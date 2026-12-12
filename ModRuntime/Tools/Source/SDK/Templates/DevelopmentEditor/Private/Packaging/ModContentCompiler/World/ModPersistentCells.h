// Copyright (c) 2026 Nelaric Contributors
/** @file ModPersistentCells.h
 * @brief Preserves non-spatial partition cells in the owning map.
 */
#pragma once

#include "CoreMinimal.h"
#include "UObject/StrongObjectPtr.h"

class UWorld;
class UWorldPartition;
class UWorldPartitionRuntimeLevelStreamingCell;

/// Runtime metadata for actors embedded in a partition's persistent level.
namespace Mod::Editor::WorldCompilation
{
/// A hash-set cell with no generated level package.
struct FPersistentCell
{
	/// The native cell retained until its owning map is serialized.
	TStrongObjectPtr<UWorldPartitionRuntimeLevelStreamingCell> Cell;
	/// Loading range of the source runtime partition.
	int32 LoadingRange = 0;
};

/// Immutable cell data and the external actors still to be embedded.
struct FPersistentCellPlan
{
	/// Persistent actor identity by migrated external package.
	TMap<FName, FGuid> PendingActors;
	/// Always-loaded cells in the order of the source partitions.
	TArray<FPersistentCell> Cells;
};

/** @brief Reconciles the generated levels with UE's final actor sets.
 * @param Partition Initialized partition with generated streaming data.
 * @param Streamed External package names and assigned actor identities.
 * @param Plan Receives the persistent cells and actor obligations.
 * @param Deadline Absolute platform-clock deadline in seconds.
 * @param Error Receives the first placement or schema error.
 * @pre Call before moving actors to their generated levels.
 * @return False on ambiguous ownership or a failed partition build.
 */
bool PlanPersistentCells(UWorldPartition& Partition, const TMap<FName, FGuid>& Streamed, FPersistentCellPlan& Plan,
                         double Deadline, FString& Error);

/** @brief Captures the native partition table with its persistent cells.
 * @param World Migrated world being serialized.
 * @param Plan Validated actor and cell plan for this world.
 * @param Capture Synchronously serializes the complete map graph.
 * @param Error Receives a diagnostic on failure.
 * @post The editor's streaming table and spatial indices are restored.
 * @return False when the table or the map cannot be serialized.
 */
bool CapturePartitionTable(UWorld& World, const FPersistentCellPlan& Plan, TFunctionRef<bool()> Capture,
                           FString& Error);
} // namespace Mod::Editor::WorldCompilation
