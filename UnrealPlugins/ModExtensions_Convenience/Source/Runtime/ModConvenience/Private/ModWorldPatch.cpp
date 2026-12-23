// Copyright (c) 2026 Nelaric Contributors
#include "ModWorldPatch.h"

#include "ConvenienceWorld.h"
#include "Components/SceneComponent.h"
#include "Engine/DataAsset.h"
#include "Engine/Level.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"

namespace Mod::Convenience
{
namespace
{
void DestroyEffect(UObject* Effect)
{
	if (auto* Actor = Cast<AActor>(Effect))
	{
		if (!Actor->IsActorBeingDestroyed())
		{
			Actor->Destroy();
		}
	}
	else if (auto* Component = Cast<USceneComponent>(Effect))
	{
		Component->DestroyComponent();
	}
}

bool RegisterPoint(USceneComponent* Point, FName Id, FName Socket, bool bAttach)
{
	const auto State = StateFor(Point);
	if (!State || !IsValid(Point->GetOwner()) || !IsHost(Point->GetOwner()))
	{
		return false;
	}
	if (Id.IsNone())
	{
		Id = Point->GetFName();
	}
	for (const auto& Existing : State->Anchors)
	{
		if (Existing->Point.Get() == Point && Existing->Id == Id && Existing->bAttach == bAttach &&
		    Existing->Socket == Socket)
		{
			return true;
		}
	}
	auto Anchor = MakeShared<FAnchor>();
	Anchor->Point = Point;
	Anchor->Level = Point->GetOwner()->GetLevel();
	Anchor->Id = Id;
	Anchor->Socket = Socket;
	Anchor->bAttach = bAttach;
	State->Anchors.Add(Anchor);
	Anchor->Apply(*State);
	return !Anchor->bRemoved;
}
} // namespace

void FAnchor::Apply(FWorldState& State)
{
	auto* Parent = Point.Get();
	auto* World = State.World.Get();
	if (!State.bReady || bApplied || bRemoved || !Parent || !World || !Parent->IsRegistered() || !Level.IsValid() ||
	    !IsValid(Parent->GetOwner()) || Parent->GetWorld() != World)
	{
		return;
	}
	bApplied = true;
	if (World->GetNetMode() == NM_Client)
	{
		return;
	}

	const FString Folder = bAttach ? TEXT("Attach/") : TEXT("Spawn/");
	const auto Entries = State.Index.FindRef(FName(Folder + Id.ToString()));
	for (const auto& Entry : Entries)
	{
		// Both class initialization and construction scripts can remove the anchor.
		UClass* Type = Cast<UClass>(State.Load(Entry.Package, true));
		if (bRemoved || !State.bReady || !Point.IsValid() || !Level.IsValid() || !Parent->IsRegistered())
		{
			return;
		}
		auto* Owner = Parent->GetOwner();
		if (!IsValid(Owner) || Owner->IsActorBeingDestroyed() || !Type ||
		    Type->HasAnyClassFlags(CLASS_Abstract | CLASS_Deprecated | CLASS_NewerVersionExists))
		{
			continue;
		}

		UObject* Effect = nullptr;
		if (bAttach && Type->IsChildOf(USceneComponent::StaticClass()))
		{
			auto* Component = ::NewObject<USceneComponent>(Owner, Type, NAME_None, RF_Transient);
			Owner->AddInstanceComponent(Component);
			Component->SetupAttachment(Parent, Socket);
			Component->RegisterComponent();
			if (!IsValid(Component) || !Component->IsRegistered() || Component->GetAttachParent() != Parent)
			{
				DestroyEffect(IsValid(Component) ? Component : nullptr);
				continue;
			}
			Effect = Component;
		}
		else if (!bAttach && Type->IsChildOf(AActor::StaticClass()))
		{
			FActorSpawnParameters Params;
			Params.Owner = Owner;
			Params.OverrideLevel = Level.Get();
			Params.ObjectFlags |= RF_Transient;
			Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
			Effect = World->SpawnActor<AActor>(Type, Parent->GetComponentTransform(), Params);
		}
		if (IsValid(Effect))
		{
			if (bRemoved || !State.bReady || !Point.IsValid())
			{
				DestroyEffect(Effect);
				return;
			}
			Effects.Add(Effect);
		}
	}
}

void FAnchor::Revert()
{
	auto Previous = MoveTemp(Effects);
	bApplied = false;
	for (int32 Index = Previous.Num() - 1; Index >= 0; --Index)
	{
		DestroyEffect(Previous[Index].Get());
	}
}

TArray<TPair<FName, UObject*>> DataEntries(const UObject* Context, FName Id, UClass* Type)
{
	TArray<TPair<FName, UObject*>> Result;
	const auto State = StateFor(Context);
	if (!State || !State->bReady || Id.IsNone())
	{
		return Result;
	}
	const auto Entries = State->Index.FindRef(FName(TEXT("Data/") + Id.ToString()));
	TSet<FName> Taken;
	for (const auto& Entry : Entries)
	{
		if (Taken.Contains(Entry.DataId))
		{
			continue;
		}
		UObject* Asset = State->Load(Entry.Package, false);
		if (IsValid(Asset) && Asset->IsA<UDataAsset>() && Asset->IsA(Type))
		{
			Taken.Add(Entry.DataId);
			Result.Emplace(Entry.DataId, Asset);
		}
	}
	return Result;
}
} // namespace Mod::Convenience

namespace Mod
{
bool SpawnAnchor(USceneComponent* Point, FName Id)
{
	return Convenience::RegisterPoint(Point, Id, NAME_None, false);
}

bool AttachAnchor(USceneComponent* Point, FName Id, FName Socket)
{
	return Convenience::RegisterPoint(Point, Id, Socket, true);
}

void RemoveAnchor(USceneComponent* Point, FName Id)
{
	if (auto State = Convenience::StateFor(Point))
	{
		const auto Anchors = State->Anchors;
		for (const auto& Anchor : Anchors)
		{
			if (Anchor->Point.Get() == Point && (Id.IsNone() || Id == Anchor->Id))
			{
				Anchor->bRemoved = true;
				State->Anchors.RemoveSingleSwap(Anchor);
				Anchor->Revert();
			}
		}
	}
}
} // namespace Mod
