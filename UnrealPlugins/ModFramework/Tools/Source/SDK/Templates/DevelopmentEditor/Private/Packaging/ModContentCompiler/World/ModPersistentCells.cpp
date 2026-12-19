// Copyright (c) 2026 Nelaric Contributors
/** @file ModPersistentCells.cpp
 * @brief Reconstructs UE 5.6 hash-set metadata for persistent actors.
 * @details Outside a cook the editor loads these actors directly and
 * omits their cells. The packaged game also needs the cells in the
 * runtime hash, without a level package or a second copy of the actors.
 */
#include "ModPersistentCells.h"

#include "Containers/ScriptArray.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Misc/ArchiveMD5.h"
#include "Misc/PackageName.h"
#include "Misc/ScopeExit.h"
#include "UObject/Package.h"
#include "UObject/UnrealType.h"
#include "WorldPartition/DataLayer/DataLayersID.h"
#include "WorldPartition/RuntimeHashSet/RuntimePartition.h"
#include "WorldPartition/RuntimeHashSet/WorldPartitionRuntimeCellDataHashSet.h"
#include "WorldPartition/RuntimeHashSet/WorldPartitionRuntimeHashSet.h"
#include "WorldPartition/WorldPartition.h"
#include "WorldPartition/WorldPartitionRuntimeLevelStreamingCell.h"
#include "WorldPartition/WorldPartitionStreamingGeneration.h"
#include "WorldPartition/WorldPartitionStreamingGenerationContext.h"
#include "WorldPartition/WorldPartitionStreamingPolicy.h"

namespace Mod::Editor::WorldCompilation
{
namespace PersistentCells
{
using FActorSet = IStreamingGenerationContext::FActorSetInstance;

// The grid implementation owns the coordinate and partition-specific
// name rules. Keep the original set order when asking it for descriptors.
struct FGrid
{
	URuntimePartition* Layer = nullptr;
	TArray<const FActorSet*> Sets;
};

bool GatherGrids(UWorldPartitionRuntimeHashSet& Hash, const IStreamingGenerationContext& Context, TArray<FGrid>& Grids,
                 double Deadline, FString& Error)
{
	TMap<const URuntimePartition*, int32> Indices;
	TMap<FName, URuntimePartition*> Resolved;
	Context.ForEachActorSetInstance(
	    [&](const FActorSet& Set)
	    {
		    if (!Error.IsEmpty() || !Set.ContainerID.IsMainContainer())
		    {
			    return;
		    }
		    if (FPlatformTime::Seconds() >= Deadline || !Set.ActorSet || !Set.ActorSetContainerInstance ||
		        !Set.ActorSetContainerInstance->ActorDescViewMap)
		    {
			    Error = TEXT("Incomplete or expired world partition generation context.");
			    return;
		    }
		    URuntimePartition*& Layer = Resolved.FindOrAdd(Set.RuntimeGrid);
		    if (!Layer)
		    {
			    // The query returns a const view, but the public virtual
			    // generation interface operates on the mutable editor layer.
			    Layer = const_cast<URuntimePartition*>(Hash.ResolveRuntimePartition(Set.RuntimeGrid));
			    if (!IsValid(Layer))
			    {
				    Error = TEXT("Cannot resolve the generated runtime grid ") + Set.RuntimeGrid.ToString();
				    return;
			    }
		    }
		    int32& Index = Indices.FindOrAdd(Layer, INDEX_NONE);
		    if (Index == INDEX_NONE)
		    {
			    // Custom partition implementations own their own metadata.
			    // Do not assign them the identity of a standard UE grid.
			    const FString Type = Layer->GetClass()->GetPathName();
			    if (Type != TEXT("/Script/Engine.RuntimePartitionLHGrid") &&
			        Type != TEXT("/Script/Engine.RuntimePartitionPersistent"))
			    {
				    return;
			    }
			    Index = Grids.AddDefaulted();
			    Grids[Index].Layer = Layer;
		    }
		    Grids[Index].Sets.Add(&Set);
	    });
	return Error.IsEmpty();
}

bool RecordActors(const FActorSet& Set, bool bPersistent, const TMap<FName, FGuid>& Streamed, FPersistentCellPlan& Plan,
                  FBox& Bounds, FString& Error)
{
	bool bContributes = false;
	Set.ForEachActor(
	    [&](const FGuid& Guid)
	    {
		    const auto* View = Set.ActorSetContainerInstance->ActorDescViewMap->FindByGuid(Guid);
		    const UClass* Type = View ? View->GetActorNativeClass() : nullptr;
		    const AActor* Defaults = IsValid(Type) ? Cast<AActor>(Type->GetDefaultObject()) : nullptr;
		    if (!IsValid(Defaults) || !Guid.IsValid())
		    {
			    Error = TEXT("Missing native actor type in the generated partition.");
			    return false;
		    }
		    // Actors referenced directly by the persistent level never
		    // contribute to the runtime cell, including its bounds.
		    if (Defaults->ShouldLevelKeepRefIfExternal())
		    {
			    return true;
		    }
		    const FName Package = View->GetActorPackage();
		    const FGuid* Claimed = Streamed.Find(Package);
		    if (Package.IsNone() || Plan.PendingActors.Contains(Package) ||
		        (bPersistent ? Claimed != nullptr : (!Claimed || *Claimed != Guid)))
		    {
			    Error = TEXT("The streaming graph disagrees with actor placement for ") + Package.ToString();
			    return false;
		    }
		    if (bPersistent)
		    {
			    Plan.PendingActors.Add(Package, Guid);
			    bContributes = true;
		    }
		    return true;
	    });
	if (bContributes)
	{
		// UE 5.6 uses the resolved bound of the whole reference cluster
		// for each member, including parented actors.
		Bounds += Set.Bounds;
	}
	return Error.IsEmpty();
}

bool CreateCell(UWorldPartitionRuntimeHashSet& Hash, URuntimePartition& Layer, const URuntimePartition::FCellDesc& Data,
                const FBox& Bounds, FPersistentCellPlan& Plan, FString& Error)
{
	UWorldPartition* Partition = Hash.GetTypedOuter<UWorldPartition>();
	const auto* Field = FindFProperty<FObjectProperty>(UWorldPartition::StaticClass(), TEXT("StreamingPolicy"));
	UObject* PolicyObject = Partition && Field ? Field->GetObjectPropertyValue_InContainer(Partition) : nullptr;
	if (!IsValid(PolicyObject) || !Field->PropertyClass ||
	    Field->PropertyClass->GetPathName() != TEXT("/Script/Engine.WorldPartitionStreamingPolicy") ||
	    !PolicyObject->IsA(Field->PropertyClass))
	{
		Error = TEXT("Missing streaming policy for persistent partition data.");
		return false;
	}
	auto* Policy = static_cast<UWorldPartitionStreamingPolicy*>(PolicyObject);
	UClass* CellType = Policy->GetRuntimeCellClass().Get();
	if (CellType != UWorldPartitionRuntimeLevelStreamingCell::StaticClass() || Data.Name.IsNone())
	{
		Error = TEXT("Unsupported persistent level streaming cell schema.");
		return false;
	}

	// The object name is a hash of the world and grid cell name. UE
	// creates that name through CreateRuntimeCell. The logical GUID
	// independently includes the layer's generation inputs.
	const FString Name = FPackageName::GetShortName(Hash.GetPackage()) + TEXT("_") + Data.Name.ToString();
	FArchiveMD5 NameHash;
	FString NameInput = Name;
	NameHash << NameInput;
	const FString ObjectName = NameHash.GetGuidFromHash().ToString(EGuidFormats::Base36Encoded);
	if (StaticFindObjectFast(UObject::StaticClass(), &Hash, FName(*ObjectName)))
	{
		Error = TEXT("Duplicate persistent partition cell ") + Name;
		return false;
	}
	FArchiveMD5 Identity;
	FName CellName = Data.Name;
	FDataLayersID Layers;
	FGuid Bundle;
	Identity << CellName << Layers << Bundle;
	Layer.AppendCellGuid(Identity);
	const FGuid Guid = Identity.GetGuidFromHash();
	auto* Cell = Cast<UWorldPartitionRuntimeLevelStreamingCell>(
	    Hash.CreateRuntimeCell(CellType, UWorldPartitionRuntimeCellDataHashSet::StaticClass(), Name, FString()));
	auto* Metadata = Cell ? Cast<UWorldPartitionRuntimeCellDataHashSet>(Cell->RuntimeCellData.Get()) : nullptr;
	if (!Guid.IsValid() || !IsValid(Metadata) || Metadata->GetOuter() != Cell || Cell->GetOuter() != &Hash ||
	    Cell->GetName() != ObjectName || Cell->GetLevelStreaming() || Cell->GetActorCount() != 0)
	{
		Error = TEXT("Cannot construct the persistent partition cell ") + Name;
		return false;
	}

	const bool bHLOD = Layer.HLODIndex != INDEX_NONE;
	Cell->SetGuid(Guid);
	Cell->SetIsAlwaysLoaded(true);
	Cell->SetIsSpatiallyLoaded(false);
	Cell->SetIsHLOD(bHLOD);
	Cell->SetBlockOnSlowLoading(!bHLOD && Data.bBlockOnSlowStreaming);
	Cell->SetClientOnlyVisible(Data.bClientOnlyVisible);
	Cell->SetCellDebugColor(Layer.DebugColor);
	Metadata->DebugName = Name;
	Metadata->GridName = Layer.Name;
	Metadata->CellBounds = Data.CellBounds;
	Metadata->ContentBounds = Bounds;
	Metadata->Priority = Data.Priority;
	Metadata->HierarchicalLevel = MAX_int32;
	Metadata->bIs2D = Data.bIs2D;

	FPersistentCell& Entry = Plan.Cells.AddDefaulted_GetRef();
	Entry.LoadingRange = Layer.LoadingRange;
	Entry.Cell.Reset(Cell);
	return true;
}

// Access the saved grid fields through the public reflected schema.
// Native spatial index pointers are deliberately outside this schema.
struct FGridTable
{
	const FArrayProperty* Rows = nullptr;
	const FNameProperty* Name = nullptr;
	const FIntProperty* Range = nullptr;
	const FArrayProperty* NonSpatial = nullptr;
	const FObjectProperty* Element = nullptr;

	bool Resolve(const UClass* Class)
	{
		Rows = FindFProperty<FArrayProperty>(Class, TEXT("RuntimeStreamingData"));
		const auto* Row = Rows ? CastField<FStructProperty>(Rows->Inner) : nullptr;
		if (!Row || !Row->Struct || Rows->ArrayFlags != EArrayPropertyFlags::None)
		{
			return false;
		}
		Name = FindFProperty<FNameProperty>(Row->Struct, TEXT("Name"));
		Range = FindFProperty<FIntProperty>(Row->Struct, TEXT("LoadingRange"));
		NonSpatial = FindFProperty<FArrayProperty>(Row->Struct, TEXT("NonSpatiallyLoadedCells"));
		Element = NonSpatial ? CastField<FObjectProperty>(NonSpatial->Inner) : nullptr;
		return Name && Range && Element && Element->PropertyClass == UWorldPartitionRuntimeCell::StaticClass();
	}

	bool Insert(FScriptArrayHelper& Data, const FPersistentCellPlan& Plan, FString& Error) const
	{
		TMap<FName, int32> Indices;
		for (int32 Index = 0; Index < Data.Num(); ++Index)
		{
			const FName Key = Name->GetPropertyValue_InContainer(Data.GetRawPtr(Index));
			if (Indices.Contains(Key))
			{
				Error = TEXT("Ambiguous runtime partition grid ") + Key.ToString();
				return false;
			}
			Indices.Add(Key, Index);
		}

		for (const FPersistentCell& Entry : Plan.Cells)
		{
			auto* Cell = Entry.Cell.Get();
			const FName Grid = Cell->RuntimeCellData->GridName;
			int32& Index = Indices.FindOrAdd(Grid, INDEX_NONE);
			if (Index == INDEX_NONE)
			{
				Index = Data.AddValue();
				Name->SetPropertyValue_InContainer(Data.GetRawPtr(Index), Grid);
				Range->SetPropertyValue_InContainer(Data.GetRawPtr(Index), Entry.LoadingRange);
			}
			void* Row = Data.GetRawPtr(Index);
			if (Range->GetPropertyValue_InContainer(Row) != Entry.LoadingRange)
			{
				Error = TEXT("Persistent and streaming grid ranges differ for ") + Grid.ToString();
				return false;
			}
			FScriptArrayHelper Cells(NonSpatial, NonSpatial->ContainerPtrToValuePtr<void>(Row));
			for (int32 Other = 0; Other < Cells.Num(); ++Other)
			{
				const auto* Existing =
				    Cast<UWorldPartitionRuntimeCell>(Element->GetObjectPropertyValue(Cells.GetRawPtr(Other)));
				if (!IsValid(Existing) || Existing->IsAlwaysLoaded() || Existing->GetGuid() == Cell->GetGuid())
				{
					Error = TEXT("Invalid non-spatial runtime cell for ") + Grid.ToString();
					return false;
				}
			}
			const int32 Added = Cells.AddValue();
			Element->SetObjectPropertyValue(Cells.GetRawPtr(Added), Cell);
		}
		return true;
	}
};
} // namespace PersistentCells

bool PlanPersistentCells(UWorldPartition& Partition, const TMap<FName, FGuid>& Streamed, FPersistentCellPlan& Plan,
                         double Deadline, FString& Error)
{
	using namespace PersistentCells;
	auto* Hash = Cast<UWorldPartitionRuntimeHashSet>(Partition.RuntimeHash.Get());
	if (!Hash || !Partition.IsMainWorldPartition())
	{
		return true;
	}

	// This second query only computes actor clusters. Generating the
	// runtime hash a second time would destroy the level associations.
	UWorldPartition::FGenerateStreamingParams Params;
	Params.SetContainerInstanceCollection(
	    Partition, FStreamingGenerationContainerInstanceCollection::ECollectionType::BaseAndEDLs);
	UWorldPartition::FGenerateStreamingContext Output;
	const auto Context = Partition.GenerateStreamingGenerationContext(Params, Output);
	TArray<FGrid> Grids;
	if (!Context || !GatherGrids(*Hash, *Context, Grids, Deadline, Error))
	{
		if (Error.IsEmpty())
		{
			Error = TEXT("Cannot obtain the partition's runtime actor sets.");
		}
		return false;
	}

	for (FGrid& Grid : Grids)
	{
		URuntimePartition::FGenerateStreamingParams Input;
		Input.ActorSetInstances = &Grid.Sets;
		URuntimePartition::FGenerateStreamingResult Result;
		if (FPlatformTime::Seconds() >= Deadline || !Grid.Layer->GenerateStreaming(Input, Result))
		{
			Error = TEXT("Could not resolve actor clusters for grid ") + Grid.Layer->Name.ToString();
			return false;
		}
		for (const auto& Descriptor : Result.RuntimeCellDescs)
		{
			FBox Bounds(ForceInit);
			const int32 Previous = Plan.PendingActors.Num();
			for (const FActorSet* Set : Descriptor.ActorSetInstances)
			{
				const bool bPersistent =
				    !Descriptor.bIsSpatiallyLoaded && Set->DataLayers.IsEmpty() && !Set->ContentBundleID.IsValid();
				if (!RecordActors(*Set, bPersistent, Streamed, Plan, Bounds, Error))
				{
					return false;
				}
			}
			if (Plan.PendingActors.Num() != Previous &&
			    !CreateCell(*Hash, *Grid.Layer, Descriptor, Bounds, Plan, Error))
			{
				return false;
			}
		}
	}
	return true;
}

bool CapturePartitionTable(UWorld& World, const FPersistentCellPlan& Plan, TFunctionRef<bool()> Capture, FString& Error)
{
	if (Plan.Cells.IsEmpty())
	{
		return Capture();
	}
	UWorldPartition* Partition = World.GetWorldPartition();
	auto* Hash = Partition ? Cast<UWorldPartitionRuntimeHashSet>(Partition->RuntimeHash.Get()) : nullptr;
	PersistentCells::FGridTable Table;
	if (!Hash || !Plan.PendingActors.IsEmpty() || !Table.Resolve(Hash->GetClass()))
	{
		Error = TEXT("Cannot serialize the persistent partition table for ") + World.GetPathName();
		return false;
	}

	// The editor's live indices borrow row addresses. Keep their original
	// allocation intact, capture a copy of only the reflected fields, then
	// restore the original allocation on both success and failure.
	void* Live = Table.Rows->ContainerPtrToValuePtr<void>(Hash);
	FScriptArray Original;
	FScriptArrayHelper Saved(Table.Rows, &Original);
	FScriptArrayHelper Data(Table.Rows, Live);
	Saved.MoveAssign(Live);
	ON_SCOPE_EXIT
	{
		Data.MoveAssign(&Original);
	};
	Table.Rows->CopyCompleteValue(Live, &Original);
	return Table.Insert(Data, Plan, Error) && Capture();
}
} // namespace Mod::Editor::WorldCompilation
