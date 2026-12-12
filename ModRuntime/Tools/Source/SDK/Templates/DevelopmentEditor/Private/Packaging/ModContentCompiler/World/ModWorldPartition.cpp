// Copyright (c) 2026 Nelaric Contributors
/** @file ModWorldPartition.cpp
 * @brief Builds streaming cells from the partition's editor actor graph.
 * @details The standard editor generates the runtime hash and streaming
 * policy. UMF owns generated package creation and the export graph.
 */
#include "ModWorldPartition.h"

#include "Engine/Level.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "GameFramework/WorldSettings.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "UObject/Class.h"
#include "UObject/Package.h"
#include "UObject/SoftObjectPath.h"
#include "UObject/SoftObjectPtr.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UObjectHash.h"
#include "UObject/UnrealType.h"
#include "WorldPartition/Cook/WorldPartitionCookPackage.h"
#include "WorldPartition/WorldPartition.h"
#include "WorldPartition/WorldPartitionRuntimeLevelStreamingCell.h"

namespace Mod::Editor::WorldCompilation
{
namespace
{
/// All source actors assigned to one runtime level in generation order.
struct FCellPlan
{
	UWorldPartitionRuntimeLevelStreamingCell* Cell = nullptr;
	FString PackageName;
	TArray<FString> Sources;
	TMap<FString, TSet<FString>> Actors;
};

bool AssignActor(const FWorldPartitionRuntimeCellObjectMapping& Mapping, const FString& Root,
                 const TSet<FString>& Sources, TSet<FString>& Claimed, FCellPlan& Plan, FString& Error)
{
	if (Mapping.bIsEditorOnly)
	{
		return true;
	}
	const FString Package = Mapping.Package.ToString();
	if (!Mapping.ContainerID.IsMainContainer() || !Mapping.PropertyOverrides.IsEmpty() ||
	    !Mapping.ContainerTransform.Equals(FTransform::Identity) ||
	    !Mapping.EditorOnlyParentTransform.Equals(FTransform::Identity))
	{
		// Instanced containers need per-instance GUIDs, duplicate object
		// identities and post-construction overrides. A direct outer
		// change would lose those semantics.
		Error = TEXT("World partition requires instanced actor transformation for ") + Package;
		return false;
	}
	if (!Package.StartsWith(Root + TEXT("__ExternalActors__/"), ESearchCase::CaseSensitive))
	{
		Error = TEXT("A generated cell refers outside the migrated actor tree: ") + Package;
		return false;
	}
	const FString File = Package.Mid(Root.Len()) + TEXT(".uasset");
	if (!Sources.Contains(File))
	{
		Error = TEXT("Missing migrated actor source in cell ") + Plan.PackageName + TEXT(": ") + File;
		return false;
	}

	if (!Plan.Actors.Contains(File))
	{
		if (Claimed.Contains(File))
		{
			Error = TEXT("An external actor package belongs to more than one cell: ") + File;
			return false;
		}
		Claimed.Add(File);
		Plan.Sources.Add(File);
	}
	TSet<FString>& Actors = Plan.Actors.FindOrAdd(File);
	const FString Path = Mapping.Path.ToString();
	if (Mapping.Path.IsNone() || Actors.Contains(Path))
	{
		Error = TEXT("Ambiguous world partition actor mapping in ") + File;
		return false;
	}
	Actors.Add(Path);
	return true;
}

bool PlanCells(UWorldPartition& Partition, const FString& Root, TConstArrayView<FString> Sources,
               TArray<FCellPlan>& Plans, FString& Error)
{
	TArray<FString> Names;
	TArray<URuntimeHashExternalStreamingObjectBase*> ExternalStreaming;
	UWorldPartition::FGenerateStreamingParams Params;
	Params.SetOutputLogType(TEXT(""));
	UWorldPartition::FGenerateStreamingContext Context;
	Context.SetLevelPackagesToGenerate(&Names).SetGeneratedExternalStreamingObjects(&ExternalStreaming);
	if (!Partition.GenerateStreaming(Params, Context))
	{
		Error = TEXT("World partition could not build the streaming graph.");
		return false;
	}
	if (!ExternalStreaming.IsEmpty())
	{
		Error = TEXT("External streaming data layers require a separate package generator.");
		return false;
	}
	const FString Parent = Partition.GetWorld()->GetPackage()->GetName();
	TSet<FString> Available;
	for (const FString& Source : Sources)
	{
		Available.Add(Source);
	}
	TSet<FString> Claimed;
	TSet<FString> Destinations;
	Names.Sort([](const FString& A, const FString& B) { return A.Compare(B, ESearchCase::CaseSensitive) < 0; });
	for (const FString& Name : Names)
	{
		if (!Name.StartsWith(TEXT("/")) || Name.Len() < 2 || Name.Mid(1).Contains(TEXT("/")))
		{
			Error = TEXT("Invalid world partition cell name ") + Name;
			return false;
		}
		const FWorldPartitionCookPackage Descriptor(Parent, Name, FWorldPartitionCookPackage::EType::Level,
		                                            FWorldPartitionPackageHash{});
		FCellPlan& Plan = Plans.AddDefaulted_GetRef();
		Plan.PackageName = Descriptor.GetFullGeneratedPath();
		Plan.Cell = Cast<UWorldPartitionRuntimeLevelStreamingCell>(Partition.GetCellForPackage(Descriptor));
		if (!IsValid(Plan.Cell) || Plan.Cell->IsAlwaysLoaded() || Plan.Cell->GetLevelStreaming() ||
		    Plan.Cell->GetPackage() != Partition.GetPackage() || Plan.Cell->GetPackageNameToCreate() != Name ||
		    Plan.PackageName.Len() >= NAME_SIZE || !FPackageName::IsValidTextForLongPackageName(Plan.PackageName) ||
		    Destinations.Contains(Plan.PackageName) || FindPackage(nullptr, *Plan.PackageName) ||
		    FPackageName::DoesPackageExist(Plan.PackageName))
		{
			Error = TEXT("Conflicting or unsupported generated level ") + Plan.PackageName;
			return false;
		}
		Destinations.Add(Plan.PackageName);
		for (const FWorldPartitionRuntimeCellObjectMapping& Mapping : Plan.Cell->GetPackages())
		{
			if (!AssignActor(Mapping, Root, Available, Claimed, Plan, Error))
			{
				return false;
			}
		}
		if (Plan.Sources.IsEmpty())
		{
			Error = TEXT("No runtime actors were found for generated level ") + Plan.PackageName;
			return false;
		}
		Plan.Sources.Sort([](const FString& A, const FString& B)
		                  { return A.Compare(B, ESearchCase::CaseSensitive) < 0; });
	}
	return true;
}

bool CreateCellWorld(const FCellPlan& Plan, UWorld& Parent, FCellWorld& Output, FString& Error)
{
	// Only a native cook commandlet may use the engine's generated
	// package population path. Generate a real level here using public
	// APIs and the cell association from UE's reflected object schema.
	FSoftObjectProperty* CellRef =
	    FindFProperty<FSoftObjectProperty>(ULevel::StaticClass(), TEXT("WorldPartitionRuntimeCell"));
	if (!CellRef || !CellRef->PropertyClass || !Plan.Cell->IsA(CellRef->PropertyClass))
	{
		Error = TEXT("The host editor has an incompatible world partition level schema.");
		return false;
	}

	Plan.Cell->CreateAndSetLevelStreaming(Plan.PackageName);
	if (!Plan.Cell->GetLevelStreaming() || Plan.Cell->GetLevelPackageName() != FName(*Plan.PackageName))
	{
		Error = TEXT("Cannot bind streaming data for cell ") + Plan.PackageName;
		return false;
	}
	UPackage* Package = CreatePackage(*Plan.PackageName);
	if (!Package)
	{
		Error = TEXT("Cannot create generated map package ") + Plan.PackageName;
		return false;
	}
	UWorld::InitializationValues Init;
	Init.InitializeScenes(false)
	    .CreatePhysicsScene(false)
	    .ShouldSimulatePhysics(false)
	    .CreateNavigation(false)
	    .CreateAISystem(false)
	    .CreateFXSystem(false)
	    .AllowAudioPlayback(false)
	    .SetTransactional(false);
	UWorld* World = UWorld::CreateWorld(Parent.WorldType, false, Parent.GetFName(), Package, false,
	                                    Parent.GetFeatureLevel(), &Init, true);
	if (!IsValid(World) || !IsValid(World->PersistentLevel) || !World->GetWorldSettings(false, false) ||
	    World->GetPackage() != Package || World->IsPartitionedWorld())
	{
		Error = TEXT("Could not assemble level for cell ") + Plan.PackageName;
		return false;
	}
	Output.World.Reset(World);
	World->SetFlags(RF_Public | RF_Standalone);
	World->GetWorldSettings()->SetReplicates(false);
	ULevel* Level = World->PersistentLevel;
	Level->LevelBuildDataId = Parent.PersistentLevel->LevelBuildDataId;
	CellRef->SetPropertyValue_InContainer(Level, FSoftObjectPtr(Plan.Cell));
	if (!Level->IsWorldPartitionRuntimeCell())
	{
		Error = TEXT("The generated level lost its cell identity: ") + Plan.PackageName;
		return false;
	}
	Package->MarkAsFullyLoaded();
	Package->ThisContainsMap();
	return true;
}

bool MoveActorPackage(UPackage& Source, ULevel& Original, ULevel& Destination, TSet<FString>& Expected, FString& Error)
{
	TArray<UObject*> Objects;
	GetObjectsWithPackage(&Source, Objects, false, RF_Transient, EInternalObjectFlags::Garbage);
	for (UObject* Object : Objects)
	{
		if (!IsValid(Object) || Object->GetFName() == NAME_PackageMetaData || Object->IsTemplate())
		{
			continue;
		}
		AActor* Actor = Cast<AActor>(Object);
		if (Actor)
		{
			if (Actor->GetOuter() != &Original || Actor->GetExternalPackage() != &Source)
			{
				Error = TEXT("Generated level has an invalid actor owner: ") + Actor->GetPathName();
				return false;
			}
			Expected.Remove(Actor->GetPathName());
			Actor->SetPackageExternal(false, false);
		}
		else if (Object->GetOuter() != &Source)
		{
			Error = TEXT("Unsupported external object in streaming cell: ") + Object->GetPathName();
			return false;
		}
		UObject* Outer = Actor ? static_cast<UObject*>(&Destination) : static_cast<UObject*>(Destination.GetPackage());
		const FString Name = Object->GetName();
		if (StaticFindObjectFast(UObject::StaticClass(), Outer, Object->GetFName()) ||
		    !Object->Rename(*Name, Outer, REN_NonTransactional | REN_DoNotDirty | REN_DontCreateRedirectors) ||
		    Object->GetPackage() != Destination.GetPackage())
		{
			Error = TEXT("Cannot preserve the cell object identity of ") + Name;
			return false;
		}
	}
	if (!Expected.IsEmpty())
	{
		Error = TEXT("Unresolved streaming actor ") + *Expected.CreateConstIterator();
		return false;
	}
	return true;
}
} // namespace

bool GenerateCells(UWorldPartition& Partition, const FString& Root, TConstArrayView<FString> Sources,
                   TArray<FCellWorld>& Cells, double Deadline, FString& Error)
{
	TArray<FCellPlan> Plans;
	if (!PlanCells(Partition, Root, Sources, Plans, Error))
	{
		return false;
	}
	UWorld& Parent = *Partition.GetWorld();
	for (FCellPlan& Plan : Plans)
	{
		FCellWorld& Cell = Cells.AddDefaulted_GetRef();
		if (!CreateCellWorld(Plan, Parent, Cell, Error))
		{
			return false;
		}
		ULevel& Level = *Cell.World->PersistentLevel;
		for (const FString& Source : Plan.Sources)
		{
			if (FPlatformTime::Seconds() >= Deadline)
			{
				Error = TEXT("Timed out materializing world partition actors.");
				return false;
			}
			const FString PackageName = Root + FPaths::ChangeExtension(Source, TEXT(""));
			UPackage* Package = LoadPackage(nullptr, *PackageName, LOAD_NoRedirects);
			if (!IsValid(Package) || !PackageName.Equals(Package->GetName(), ESearchCase::CaseSensitive))
			{
				Error = TEXT("Cannot load the actor package ") + PackageName;
				return false;
			}
			Package->FullyLoad();
			if (!MoveActorPackage(*Package, *Parent.PersistentLevel, Level, Plan.Actors.FindChecked(Source), Error))
			{
				return false;
			}
		}
		Cell.Sources = MoveTemp(Plan.Sources);
		Partition.ApplyRuntimeCellsTransformerStack(&Level);
		// Actor references across cells are soft paths. Use the policy
		// built for this partition to map each source actor to its cell.
		FSoftObjectPathFixupArchive Fixup(
		    [&Partition](FSoftObjectPath& Path)
		    {
			    if (!Path.IsNull())
			    {
				    Partition.RemapSoftObjectPath(Path);
			    }
		    });
		Fixup.Fixup(&Level);
	}
	return true;
}
} // namespace Mod::Editor::WorldCompilation
