// Copyright (c) 2026 Nelaric Contributors
/** @file ModWorldCompiler.cpp
 * @brief Captures migrated worlds and accounts for external objects.
 */
#include "ModWorldCompiler.h"

#include "ModPersistentCells.h"
#include "ModWorldPartition.h"
#include "Packaging/ModContentCompiler/ModPortableArchive.h"

#include "ActorFolder.h"
#include "Algo/Unique.h"
#include "AssetRegistry/AssetData.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "Editor.h"
#include "Editor/EditorEngine.h"
#include "Engine/Level.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "GameFramework/WorldSettings.h"
#include "HAL/PlatformProperties.h"
#include "Interfaces/ITargetPlatform.h"
#include "Interfaces/ITargetPlatformManagerModule.h"
#include "Misc/CoreMisc.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "UObject/LinkerInstancingContext.h"
#include "UObject/ObjectSaveContext.h"
#include "UObject/Package.h"
#include "UObject/SoftObjectPath.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UObjectHash.h"
#include "WorldPartition/ActorDescContainer.h"
#include "WorldPartition/ActorDescContainerInstance.h"
#include "WorldPartition/WorldPartitionActorDescUtils.h"
#include "WorldPartition/WorldPartitionClassDescRegistry.h"
#include "WorldPartition/WorldPartition.h"
#include "WorldPartition/WorldPartitionActorDescInstance.h"

namespace Mod::Editor
{
namespace WorldCompilation
{
using namespace ModContent;

constexpr TCHAR ActorsDirectory[] = TEXT("__ExternalActors__/");
constexpr TCHAR ObjectsDirectory[] = TEXT("__ExternalObjects__/");

// The author commandlet works on private migrated packages. Preparing
// the original project world would dirty actors and their linkage.
bool ValidSnapshot(const UWorld& World, const UPackage& Package)
{
	return World.GetPackage() == &Package && !World.IsGameWorld() && !World.IsTemplate() &&
	       IsValid(World.PersistentLevel) && World.PersistentLevel->GetOuter() == &World &&
	       World.PersistentLevel->OwningWorld == &World && World.GetWorldSettings(false, false) &&
	       !Package.HasAnyPackageFlags(PKG_Cooked | PKG_PlayInEditor);
}

// AssetTools discards its temporary packages and records them as empty.
// A new mount and a synchronous rescan do not clear those tombstones.
// Restore only descriptors from the migrated packages owned by this map.
bool RestoreActors(UWorldPartition& Partition, const FString& Root, TConstArrayView<FString> Sources, double Deadline,
                   FString& Error)
{
	if (Sources.IsEmpty())
	{
		return true;
	}
	UActorDescContainerInstance* Instance = Partition.GetActorDescContainerInstance();
	UActorDescContainer* Container = Instance->GetContainer();
	if (!Container || Container->GetContainerPackage() != Partition.GetWorld()->GetPackage()->GetFName())
	{
		Error = TEXT("The partition descriptor container does not own the migrated map.");
		return false;
	}
	IAssetRegistry& Registry = IAssetRegistry::GetChecked();
	const TSet<FName> Empty = Registry.GetCachedEmptyPackagesCopy();
	TArray<FAssetData> Records;
	TSet<FTopLevelAssetPath> Classes;
	for (const FString& Path : Sources)
	{
		if (!Path.StartsWith(ActorsDirectory, ESearchCase::CaseSensitive))
		{
			continue;
		}
		const FString Name = Root + FPaths::ChangeExtension(Path, TEXT(""));
		const FName PackageName(*Name);
		if (!Empty.Contains(PackageName))
		{
			continue;
		}
		FString Filename;
		if (FPlatformTime::Seconds() >= Deadline ||
		    !FPackageName::TryConvertLongPackageNameToFilename(Name, Filename, TEXT(".uasset")))
		{
			Error = TEXT("Cannot read the migrated actor package ") + Name;
			return false;
		}
		IAssetRegistry::FLoadPackageRegistryData Saved;
		Registry.LoadPackageRegistryData(Filename, Saved);
		if (Saved.Data.Num() != 1 || Saved.Data[0].PackageName != PackageName ||
		    Saved.Data[0].GetSoftObjectPath().GetLongPackageFName() != Container->GetContainerPackage() ||
		    !FWorldPartitionActorDescUtils::IsValidActorDescriptorFromAssetData(Saved.Data[0]))
		{
			Error = TEXT("Invalid migrated actor package metadata for ") + Name;
			return false;
		}
		Classes.Add(Saved.Data[0].AssetClassPath);
		Records.Add(MoveTemp(Saved.Data[0]));
	}
	auto& ClassRegistry = FWorldPartitionClassDescRegistry::Get();
	ClassRegistry.PrefetchClassDescs(Classes.Array());
	TArray<FWorldPartitionActorDesc*> Added;
	TSet<FGuid> Pending;
	for (const FAssetData& Asset : Records)
	{
		if (FPlatformTime::Seconds() >= Deadline)
		{
			Error = TEXT("Timed out preparing migrated world partition descriptors.");
			return false;
		}
		auto Desc = FWorldPartitionActorDescUtils::GetActorDescriptorFromAssetData(Asset);
		if (!Desc || !Desc->GetGuid().IsValid() || !Desc->GetNativeClass().IsValid() ||
		    (Desc->GetBaseClass().IsValid() && !ClassRegistry.IsRegisteredClass(Desc->GetBaseClass())) ||
		    Desc->GetActorPackage() != Asset.PackageName || Desc->GetActorSoftPath() != Asset.GetSoftObjectPath() ||
		    Container->GetActorDesc(Desc->GetGuid()) || Container->GetActorDescByPath(Desc->GetActorSoftPath()))
		{
			Error = TEXT("Invalid or duplicate migrated actor descriptor in ") + Asset.PackageName.ToString();
			return false;
		}
		FWorldPartitionActorDesc* Actor = Desc.Release();
		Container->RegisterActorDescriptor(Actor);
		Added.Add(Actor);
		Pending.Add(Actor->GetGuid());
	}
	// UE stores relative bounds. Resolve parents before their children
	// and publish only descriptors with a complete world transform.
	TArray<FWorldPartitionActorDesc*> Chain;
	TArray<FWorldPartitionActorDesc*> Ordered;
	for (auto* Actor : Added)
	{
		Chain.Reset();
		while (Actor && Pending.Remove(Actor->GetGuid()))
		{
			Chain.Add(Actor);
			const FGuid Parent = Actor->GetParentActor();
			if (!Parent.IsValid())
			{
				break;
			}
			Actor = Container->GetActorDesc(Parent);
			if (!Actor || (!Pending.Contains(Parent) && Chain.Contains(Actor)))
			{
				Error = TEXT("Missing or cyclic parent in the migrated actor hierarchy.");
				return false;
			}
		}
		while (!Chain.IsEmpty())
		{
			auto* Current = Chain.Pop(EAllowShrinking::No);
			Current->UpdateActorToWorld();
			Ordered.Add(Current);
		}
	}
	for (auto* Actor : Ordered)
	{
		Container->OnActorDescAdded(Actor);
		if (!Instance->GetActorDescInstance(Actor->GetGuid()))
		{
			Error = TEXT("Could not register the migrated actor ") + Actor->GetActorSoftPath().ToString();
			return false;
		}
	}
	return true;
}

bool AttachObjects(UWorld& World, UPackage& Source, bool bActors, TArray<AActor*>& Loaded, FString& Error)
{
	ULevel& Level = *World.PersistentLevel;
	TArray<UObject*> Objects;
	GetObjectsWithPackage(&Source, Objects, false, RF_Transient, EInternalObjectFlags::Garbage);
	bool bFoundOwner = false;
	for (UObject* Object : Objects)
	{
		if (Object->GetFName() == NAME_PackageMetaData || Object->IsTemplate())
		{
			continue;
		}
		if (Object->GetOuter() == &Source)
		{
			// Actor packages may have companion objects directly under
			// the package. PreSaveRoot moves these with the owning actor.
			if (!bActors && !IsEditorOnlyObject(Object))
			{
				Error = TEXT("Unowned runtime object in external package ") + Object->GetPathName();
				return false;
			}
			continue;
		}
		if (!Object->IsIn(&World))
		{
			Error = TEXT("External object belongs to a different world: ") + Object->GetPathName();
			return false;
		}
		if (AActor* Actor = Cast<AActor>(Object))
		{
			if (!bActors || Actor->GetOuter() != &Level || Actor->GetExternalPackage() != &Source)
			{
				Error = TEXT("Invalid level owner for ") + Actor->GetPathName();
				return false;
			}
			// A missing descriptor must not silently turn a streamed actor
			// into an always-loaded actor in the persistent level.
			const UWorldPartition* Partition = World.GetWorldPartition();
			if (Partition && Actor->IsMainPackageActor() && !Actor->ShouldLevelKeepRefIfExternal() &&
			    !IsEditorOnlyObject(Actor))
			{
				const auto* Container = Partition->GetActorDescContainerInstance();
				const auto* Desc = Container ? Container->GetActorDescInstance(Actor->GetActorGuid()) : nullptr;
				if (!Desc || Desc->GetActorPackage() != Source.GetFName() ||
				    Desc->GetActorName() != Actor->GetFName() || Desc->GetActorSoftPath() != FSoftObjectPath(Actor))
				{
					Error = TEXT("Missing or stale world partition descriptor for ") + Actor->GetPathName();
					return false;
				}
			}
			Loaded.Add(Actor);
			bFoundOwner = true;
		}
		else if (!bActors)
		{
			// Folders are authoring state. Keep them in L0 and keep
			// explicitly external gameplay subobjects in the map graph.
			if (!Object->IsA<UActorFolder>() && !IsEditorOnlyObject(Object))
			{
				if (Object->GetExternalPackage() != &Source)
				{
					Error = TEXT("External object has no package binding: ") + Object->GetPathName();
					return false;
				}
				Object->SetExternalPackage(nullptr);
			}
			bFoundOwner = true;
		}
	}
	if (!bFoundOwner)
	{
		Error = TEXT("An external package contains no object owned by the map: ") + Source.GetName();
	}
	return bFoundOwner;
}

bool CollectPersistentSources(UWorld& World, TConstArrayView<FString> Sources, const FString& Root,
                              const TArray<FCellWorld>& Cells, TArray<FString>& Persistent, FPersistentCellPlan& Plan,
                              double Deadline, FString& Error)
{
	TArray<AActor*> Loaded;
	FLinkerInstancingContext Instancing(false);
	TSet<FString> Assigned;
	for (const FCellWorld& Cell : Cells)
	{
		for (const FString& File : Cell.Sources)
		{
			Assigned.Add(File);
		}
	}
	for (const FString& Path : Sources)
	{
		if (Assigned.Contains(Path))
		{
			continue;
		}
		if (FPlatformTime::Seconds() >= Deadline)
		{
			Error = TEXT("Timed out collecting external map objects.");
			return false;
		}
		const FString Name = Root + FPaths::ChangeExtension(Path, TEXT(""));
		UPackage* External = LoadPackage(nullptr, *Name, LOAD_NoRedirects, nullptr, &Instancing);
		if (!IsValid(External) || !Name.Equals(External->GetName(), ESearchCase::CaseSensitive))
		{
			Error = TEXT("Cannot load external world source ") + Name;
			return false;
		}
		External->FullyLoad();
		const bool bActorSource = Path.StartsWith(ActorsDirectory, ESearchCase::CaseSensitive);
		if (!AttachObjects(World, *External, bActorSource, Loaded, Error))
		{
			return false;
		}
		Persistent.Add(Path);
	}
	if (!Loaded.IsEmpty())
	{
		// UE keeps existing actors, queues children after their parents and
		// runs construction scripts for actors added to an initialized level.
		World.PersistentLevel->AddLoadedActors(Loaded);
	}
	// A file present on disk is insufficient. Each actor assigned to a
	// persistent cell must now belong to the actual persistent level.
	for (const AActor* Actor : World.PersistentLevel->Actors)
	{
		if (!IsValid(Actor) || !Actor->IsMainPackageActor() || !Actor->GetExternalPackage())
		{
			continue;
		}
		FGuid Expected;
		if (Plan.PendingActors.RemoveAndCopyValue(Actor->GetExternalPackage()->GetFName(), Expected) &&
		    (Expected != Actor->GetActorGuid() || Actor->GetOuter() != World.PersistentLevel ||
		     IsEditorOnlyObject(Actor)))
		{
			Error = TEXT("Unexpected actor in a persistent cell: ") + Actor->GetPathName();
			return false;
		}
	}
	if (!Plan.PendingActors.IsEmpty())
	{
		Error = TEXT("Missing actor for persistent cell source ") +
		        Plan.PendingActors.CreateConstIterator().Key().ToString();
		return false;
	}
	return true;
}

bool CaptureActors(const ULevel& Level, TSet<FString>& Required, FString& Error)
{
	for (const AActor* Actor : Level.Actors)
	{
		if (!IsValid(Actor) || Actor->HasAnyFlags(RF_Transient) || IsEditorOnlyObject(Actor) ||
		    (!Actor->NeedsLoadForClient() && !Actor->NeedsLoadForServer()))
		{
			continue;
		}
		const FString Name = Actor->GetName();
		if (Actor->GetOuter() != &Level || Actor->GetPackage() != Level.GetPackage() || Required.Contains(Name))
		{
			Error = TEXT("Actor could not be embedded exactly once: ") + Actor->GetPathName();
			return false;
		}
		Required.Add(Name);
	}
	return true;
}

bool CaptureWorld(UWorld& World, TArray<FString>&& Sources, const ITargetPlatform& Target, FPortablePackage& Graph,
                  const FPersistentCellPlan& Plan, FString& Error)
{
	// Run the public world save hooks before discovering symbols. UE
	// temporarily detaches external actors during this interval. Otherwise
	// ULevel::Serialize intentionally omits those actors from the map.
	FObjectSaveContextData Save;
	Save.TargetPlatform = &Target;
	Save.OriginalPackageFlags = World.GetPackage()->GetPackageFlags();
	Save.Object = &World;
	Save.ObjectSaveContextPhase = EObjectSaveContextPhase::PreSave;
	Save.bProceduralSave = true;
	World.PreSaveRoot(FObjectPreSaveRootContext(Save));
	Save.bSaveSucceeded = false;
	ON_SCOPE_EXIT
	{
		Save.Object = &World;
		Save.ObjectSaveContextPhase = EObjectSaveContextPhase::PostSave;
		World.PostSaveRoot(FObjectPostSaveRootContext(Save));
	};
	ULevel& Level = *World.PersistentLevel;
	Save.Object = &Level;
	// Dispatch through UObject so installed builds need only the public
	// virtual entry point, including for modules exporting minimal types.
	static_cast<UObject&>(Level).PreSave(FObjectPreSaveContext(Save));
	TSet<FString> Actors;
	auto Capture = [&]() { return CompilePackage(*World.GetPackage(), Graph, Error); };
	if (!CaptureActors(Level, Actors, Error) || !CapturePartitionTable(World, Plan, Capture, Error))
	{
		return false;
	}

	const int32 LevelIndex = Graph.Exports.IndexOfByPredicate([&Level](const FPortableExport& Export)
	                                                          { return Export.ObjectName == Level.GetName(); });
	if (LevelIndex == INDEX_NONE || (Graph.PackageFlags & PKG_ContainsMap) == 0)
	{
		Error = TEXT("Missing persistent level in ") + World.GetPathName();
		return false;
	}
	for (const FPortableExport& Export : Graph.Exports)
	{
		if (Export.Outer == LevelIndex + 1)
		{
			Actors.Remove(Export.ObjectName);
		}
	}
	if (!Actors.IsEmpty())
	{
		Error = TEXT("Missing actor in compiled level: ") + *Actors.CreateConstIterator();
		return false;
	}
	Graph.SourcePackages = MoveTemp(Sources);
	Save.bSaveSucceeded = true;
	return true;
}

bool CaptureCell(FCellWorld& Cell, const ITargetPlatform& Target, FPortableContent& Content, FString& Error)
{
	UWorld* World = Cell.World.Get();
	bool bForcedInitialization = false;
	const bool bCreatedPhysics = GEditor->InitializePhysicsSceneForSaveIfNecessary(World, bForcedInitialization);
	ON_SCOPE_EXIT
	{
		if (bCreatedPhysics)
		{
			GEditor->CleanupPhysicsSceneThatWasInitializedForSave(World, bForcedInitialization);
		}
	};
	return CaptureWorld(*World, MoveTemp(Cell.Sources), Target, Content.Packages.AddDefaulted_GetRef(), {}, Error);
}
} // namespace WorldCompilation

bool FWorldSources::Build(TConstArrayView<ModContent::FSourceFile> Files, FString& Error)
{
	using namespace WorldCompilation;
	ExternalFiles.Reset();
	ExternalByMap.Reset();
	for (const FSourceFile& File : Files)
	{
		if (File.Path.EndsWith(TEXT(".umap"), ESearchCase::CaseSensitive))
		{
			ExternalByMap.FindOrAdd(File.Path.LeftChop(5));
		}
	}

	for (const FSourceFile& File : Files)
	{
		if (!File.Path.EndsWith(TEXT(".uasset"), ESearchCase::CaseSensitive))
		{
			continue;
		}
		const bool bActors = File.Path.StartsWith(ActorsDirectory, ESearchCase::CaseSensitive);
		if (!bActors && !File.Path.StartsWith(ObjectsDirectory, ESearchCase::CaseSensitive))
		{
			continue;
		}
		// The two UE actor naming schemes have different hash widths,
		// but both use three components below the owning world path.
		const int32 Base = bActors ? UE_ARRAY_COUNT(ActorsDirectory) - 1 : UE_ARRAY_COUNT(ObjectsDirectory) - 1;
		FString Owner = File.Path.Mid(Base);
		for (int32 Component = 0; Component < 3; ++Component)
		{
			Owner = FPaths::GetPath(Owner);
		}
		if (TArray<FString>* Sources = ExternalByMap.Find(Owner))
		{
			Sources->Add(File.Path);
			ExternalFiles.Add(File.Path);
		}
		else if (bActors)
		{
			Error = TEXT("No migrated world owns ") + File.Path;
			return false;
		}
		// External objects belonging to ordinary assets stay standalone.
	}
	return true;
}

bool FWorldSources::IsExternal(const FString& Path) const
{
	return ExternalFiles.Contains(Path);
}

bool FWorldSources::Compile(UPackage& Package, ModContent::FPortableContent& Content, double Deadline,
                            FString& Error) const
{
	using namespace WorldCompilation;
	const FString Root = TEXT("/") + Content.PluginName + TEXT("/");
	const FString PackageName = Package.GetName();
	const TArray<FString>* Sources = ExternalByMap.Find(PackageName.Mid(Root.Len()));
	UWorld* World = UWorld::FindWorldInPackage(&Package);
	const ITargetPlatform* Target =
	    GetTargetPlatformManagerRef().FindTargetPlatform(FPlatformProperties::IniPlatformName());
	if (!GEditor || !IsRunningCommandlet() || !Sources || !PackageName.StartsWith(Root, ESearchCase::CaseSensitive) ||
	    !IsValid(World) || !ValidSnapshot(*World, Package) || !Target || Target->HasEditorOnlyData())
	{
		Error = TEXT("Expected a migrated, inactive world and a game serialization context for ") + PackageName;
		return false;
	}
	TStrongObjectPtr<UWorld> KeepAlive(World);
	bool bForcedInitialization = false;
	const bool bCreatedPhysics = GEditor->InitializePhysicsSceneForSaveIfNecessary(World, bForcedInitialization);
	ON_SCOPE_EXIT
	{
		if (bCreatedPhysics)
		{
			GEditor->CleanupPhysicsSceneThatWasInitializedForSave(World, bForcedInitialization);
		}
	};

	UWorldPartition* Partition = World->GetWorldPartition();
	bool bInitializedHere = false;
	bool bStreamingStarted = false;
	ON_SCOPE_EXIT
	{
		if (bStreamingStarted)
		{
			Partition->FlushStreaming();
		}
		if (bInitializedHere)
		{
			Partition->Uninitialize();
		}
	};

	TArray<FCellWorld> Cells;
	FPersistentCellPlan Plan;
	if (Partition)
	{
		if (!Partition->IsInitialized())
		{
			if (!Partition->CanInitialize(World))
			{
				Error = TEXT("Cannot initialize world partition in ") + PackageName;
				return false;
			}
			Partition->Initialize(World, FTransform::Identity);
			bInitializedHere = true;
		}
		if (!Partition->IsInitialized() || Partition->GetWorld() != World || !Partition->CanGenerateStreaming() ||
		    !Partition->GetActorDescContainerInstance())
		{
			Error = TEXT("The world partition has no isolated generation context: ") + PackageName;
			return false;
		}
		if (!RestoreActors(*Partition, Root, *Sources, Deadline, Error))
		{
			return false;
		}
		bStreamingStarted = true;
		if (!GenerateCells(*Partition, Root, *Sources, Cells, Plan, Deadline, Error))
		{
			return false;
		}
	}
	TArray<FString> Persistent;
	if (!CollectPersistentSources(*World, *Sources, Root, Cells, Persistent, Plan, Deadline, Error))
	{
		return false;
	}
	if (Partition)
	{
		FSoftObjectPathFixupArchive Remap(
		    [Partition](FSoftObjectPath& Path)
		    {
			    if (!Path.IsNull())
			    {
				    Partition->RemapSoftObjectPath(Path);
			    }
		    });
		Remap.Fixup(World->PersistentLevel);
	}
	const int32 OwnerIndex = Content.Packages.Num();
	if (!CaptureWorld(*World, MoveTemp(Persistent), *Target, Content.Packages.AddDefaulted_GetRef(), Plan, Error))
	{
		return false;
	}
	for (FCellWorld& Cell : Cells)
	{
		if (FPlatformTime::Seconds() >= Deadline)
		{
			Error = TEXT("Timed out compiling world partition cells.");
			return false;
		}
		if (!CaptureCell(Cell, *Target, Content, Error))
		{
			return false;
		}
		FPortablePackage& Generated = Content.Packages.Last();
		Generated.SoftReferences.AddUnique(PackageName);
		Generated.SoftReferences.Sort([](const FString& A, const FString& B)
		                              { return A.Compare(B, ESearchCase::CaseSensitive) < 0; });
		Content.Packages[OwnerIndex].SoftReferences.Add(Generated.PackageName);
	}
	if (!Cells.IsEmpty())
	{
		TArray<FString>& References = Content.Packages[OwnerIndex].SoftReferences;
		References.Sort([](const FString& A, const FString& B)
		                { return A.Compare(B, ESearchCase::CaseSensitive) < 0; });
		References.SetNum(Algo::Unique(References), EAllowShrinking::No);
	}
	return true;
}
} // namespace Mod::Editor
