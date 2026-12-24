// Copyright (c) 2026 Nelaric Contributors
#include "ModConvenience.h"

#include "Components/SceneComponent.h"
#include "ConvenienceWorld.h"
#include "Engine/Level.h"
#include "Engine/World.h"
#include "ModBehavior.h"
#include "ModExtensionSubsystem.h"
#include "ModInstance.h"
#include "ModLoader.h"
#include "Modules/ModuleManager.h"

namespace Mod::Convenience
{
namespace
{
TMap<TWeakObjectPtr<UWorld>, TSharedPtr<FWorldState>> Worlds;

// The loader's notification can precede admission. Rebuild only from the
// World selection, outside loader dispatch.
void InvalidateCatalogs()
{
	for (auto& Pair : Worlds)
	{
		Pair.Value->bCatalogDirty = true;
	}
}
} // namespace

bool IsHost(const UObject* Context)
{
	if (!IsValid(Context))
	{
		return false;
	}
	for (auto* Outer = Context; Outer; Outer = Outer->GetOuter())
	{
		if (Outer->IsA<UModInstance>() || Outer->IsA<UModBehavior>())
		{
			return false;
		}
	}
	return !Context->GetClass()->GetOutermost()->GetName().StartsWith(TEXT("/Mod_"));
}

FString SaveNamespace(const UObject* Context)
{
	for (auto* Outer = Context; Outer; Outer = Outer->GetOuter())
	{
		if (const auto* Instance = Cast<UModInstance>(Outer))
		{
			return Instance->GetModId();
		}
	}
	FString Package = Context->GetClass()->GetOutermost()->GetName();
	if (Package.RemoveFromStart(TEXT("/Mod_")))
	{
		FString Guid;
		FString Rest;
		if (Package.Split(TEXT("/"), &Guid, &Rest) && Guid.Len() == 32)
		{
			return Guid.ToLower();
		}
		return {};
	}
	return IsHost(Context) ? TEXT("Game") : FString();
}

TSharedPtr<FWorldState> StateFor(const UObject* Context)
{
	if (!IsInGameThread() || !IsValid(Context) || Context->IsTemplate())
	{
		return {};
	}
	UWorld* World = Context->GetWorld();
	if (!IsValid(World) || World->bIsTearingDown || !World->IsGameWorld())
	{
		return {};
	}
	TSharedPtr<FWorldState>& Entry = Worlds.FindOrAdd(World);
	if (!Entry)
	{
		Entry = MakeShared<FWorldState>();
		Entry->World = World;
	}
	auto State = Entry;
	State->Refresh();
	return State->bClosed ? nullptr : State;
}

void FMember::Apply()
{
	if (bRemoved || bInstalled || !Owner.IsValid())
	{
		return;
	}
	bInstalled = true;
	auto RestoreAction = Install(*Owner.Get());
	// Asset loads can re-enter game code and remove this binding.
	if (bRemoved || !bInstalled)
	{
		if (RestoreAction && Owner.IsValid())
		{
			RestoreAction(*Owner.Get());
		}
		return;
	}
	Undo = MoveTemp(RestoreAction);
}

void FMember::Restore()
{
	bInstalled = false;
	auto Action = MoveTemp(Undo);
	if (Action && Owner.IsValid())
	{
		Action(*Owner.Get());
	}
}

bool UnbindMember(UObject* Owner, const void* Member)
{
	const auto State = StateFor(Owner);
	if (!State)
	{
		return false;
	}
	const int32 Index = State->Members.IndexOfByPredicate(
	    [Owner, Member](const auto& Item) { return Item->Owner.Get() == Owner && Item->Address == Member; });
	if (Index == INDEX_NONE)
	{
		return false;
	}
	auto Previous = State->Members[Index];
	State->Members.RemoveAtSwap(Index);
	Previous->bRemoved = true;
	Previous->Restore();
	return true;
}

bool BindMember(UObject* Owner, const void* Member, FName Id, TFunction<FMemberAction(UObject&)> Install)
{
	const auto State = StateFor(Owner);
	if (!State || !Member || Id.IsNone())
	{
		return false;
	}
	for (const auto& Existing : State->Members)
	{
		if (Existing->Address == Member && Existing->Owner.Get() == Owner && Existing->Id == Id)
		{
			return true;
		}
	}
	UnbindMember(Owner, Member);
	auto Entry = MakeShared<FMember>();
	Entry->Owner = Owner;
	Entry->Address = Member;
	Entry->Id = Id;
	Entry->Install = MoveTemp(Install);
	State->Members.Add(Entry);
	if (State->bReady)
	{
		Entry->Apply();
	}
	return !Entry->bRemoved;
}

void FWorldState::Refresh()
{
	if (bClosed || bUpdating)
	{
		return;
	}
	auto* Extensions = World.IsValid() ? World->GetSubsystem<UModExtensionSubsystem>() : nullptr;
	const bool bNowReady = Extensions && Extensions->IsReady();
	const bool bTransition = bNowReady != bReady;
	if (!bTransition && (!bReady || (!bCatalogDirty && Extensions->MatchesGameplayDigest(ContentDigest))))
	{
		return;
	}
	TGuardValue<bool> Guard(bUpdating, true);
	bReady = bNowReady;
	bCatalogDirty = false;
	if (bReady)
	{
		Catalog(*Extensions);
	}
	ResolveSlots();
	if (!bTransition || bClosed)
	{
		return;
	}
	// Calling an installer, spawning an Actor or destroying it may change both lists.
	const auto Fields = Members;
	const auto Points = Anchors;
	for (const auto& Field : Fields)
	{
		if (bReady)
		{
			Field->Apply();
		}
		else
		{
			Field->Restore();
		}
	}
	for (const auto& Point : Points)
	{
		if (bReady)
		{
			Point->Apply(*this);
		}
		else
		{
			Point->Revert();
		}
	}
	if (!bReady)
	{
		Callers.Reset();
		Published.Reset();
		GameplayDigest.Reset();
		ContentDigest.Reset();
		Revisions.Reset();
		Index.Reset();
		Assets.Reset();
	}
}

void FWorldState::Tick()
{
	Refresh();
	TickSlots();
	if (bReady && (Published.Num() || Callers.Num()))
	{
		UpdateServices();
	}
	Members.RemoveAllSwap([](const auto& Field) { return !Field->Owner.IsValid(); });
	Listeners.RemoveAllSwap([](const auto& Listener) { return !Listener->Owner.IsValid(); });
	for (auto It = Providers.CreateIterator(); It; ++It)
	{
		if (!It.Value().Owner.IsValid() || It.Value().Owner->GetWorld() != World.Get() ||
		    !It.Value().Instance.IsValid())
		{
			It.RemoveCurrent();
		}
	}
	auto Prune = [this](auto& Entries)
	{
		for (auto It = Entries.CreateIterator(); It; ++It)
		{
			if (!It.Value().Owner.IsValid() || It.Value().Owner->GetWorld() != World.Get() ||
			    !It.Value().Object.IsValid())
			{
				It.RemoveCurrent();
			}
		}
	};
	Prune(Objects);
	Prune(Factories);
	// Do not allocate a snapshot on frames with no anchor transitions.
	for (int32 I = Anchors.Num() - 1; I >= 0 && I < Anchors.Num(); --I)
	{
		auto Point = Anchors[I];
		if (!Point->Point.IsValid())
		{
			Anchors.RemoveAtSwap(I);
			Point->bRemoved = true;
			Point->Revert();
		}
		else if (bReady && !Point->bApplied)
		{
			Point->Apply(*this);
		}
	}
}

void FWorldState::RemoveLevel(ULevel* Level)
{
	const auto Points = Anchors;
	for (const auto& Point : Points)
	{
		if (Point->Level.Get() == Level)
		{
			Anchors.RemoveSingleSwap(Point);
			Point->bRemoved = true;
			Point->Revert();
		}
	}
}

void FWorldState::Close()
{
	bClosed = true;
	bReady = false;
	CloseSlots();
	for (const auto& Field : Members)
	{
		Field->bRemoved = true;
		Field->Restore();
	}
	for (const auto& Point : Anchors)
	{
		Point->bRemoved = true;
		Point->Revert();
	}
	Objects.Reset();
	Factories.Reset();
	Providers.Reset();
	Callers.Reset();
	Published.Reset();
	Listeners.Reset();
	Assets.Reset();
}

class FConvenienceModule final : public IModuleInterface
{
public:
	void StartupModule() override
	{
		auto& LoaderModule = Loader::IModLoaderModule::Get();
		Loaded = LoaderModule.OnLoadCompleted().AddLambda(
		    [](Loader::ELoadOrigin, const FString&, TConstArrayView<Loader::FLoadResult>) { InvalidateCatalogs(); });
		Unloading =
		    LoaderModule.OnBeforeUnload().AddLambda([](const Loader::FMountedPackage&) { InvalidateCatalogs(); });
		Tick = FWorldDelegates::OnWorldTickStart.AddLambda(
		    [](UWorld* World, ELevelTick, float)
		    {
			    if (auto State = Worlds.FindRef(World))
			    {
				    State->Tick();
			    }
		    });
		LevelRemoved = FWorldDelegates::LevelRemovedFromWorld.AddLambda(
		    [](ULevel* Level, UWorld* World)
		    {
			    if (auto State = Worlds.FindRef(World); State && Level)
			    {
				    State->RemoveLevel(Level);
			    }
		    });
		Cleanup = FWorldDelegates::OnWorldCleanup.AddLambda(
		    [](UWorld* World, bool, bool)
		    {
			    if (auto State = Worlds.FindRef(World))
			    {
				    State->Close();
				    Worlds.Remove(World);
			    }
			    RemoveSaveBindings(World);
		    });
		StartNetworking();
	}

	void ShutdownModule() override
	{
		if (auto* LoaderModule = FModuleManager::GetModulePtr<Loader::IModLoaderModule>(TEXT("ModLoader")))
		{
			LoaderModule->OnLoadCompleted().Remove(Loaded);
			LoaderModule->OnBeforeUnload().Remove(Unloading);
		}
		StopNetworking();
		FWorldDelegates::OnWorldTickStart.Remove(Tick);
		FWorldDelegates::LevelRemovedFromWorld.Remove(LevelRemoved);
		FWorldDelegates::OnWorldCleanup.Remove(Cleanup);
		TArray<TSharedPtr<FWorldState>> States;
		Worlds.GenerateValueArray(States);
		for (const auto& State : States)
		{
			State->Close();
		}
		Worlds.Reset();
		StopSaving();
	}

private:
	FDelegateHandle Loaded;
	FDelegateHandle Unloading;
	FDelegateHandle Tick;
	FDelegateHandle Cleanup;
	FDelegateHandle LevelRemoved;
};
} // namespace Mod::Convenience

IMPLEMENT_MODULE(Mod::Convenience::FConvenienceModule, ModConvenience)
