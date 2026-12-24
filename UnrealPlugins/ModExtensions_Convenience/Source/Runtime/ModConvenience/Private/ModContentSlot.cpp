// Copyright (c) 2026 Nelaric Contributors
#include "ModContentSlot.h"

#include "ConvenienceWorld.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "Misc/PackageName.h"
#include "Misc/ScopeExit.h"
#include "ModExtensionSubsystem.h"
#include "ModLoader.h"

namespace Mod::Convenience
{
namespace
{
bool ParsePath(FString Relative, FName& Key, FName& DataId, FName& Permission)
{
	FString Kind;
	FString Id;
	if (!Relative.Split(TEXT("/"), &Kind, &Id) || Id.IsEmpty())
	{
		return false;
	}
	if (Kind.Equals(TEXT("Slots"), ESearchCase::IgnoreCase))
	{
		FString Group;
		FString Entry;
		if (!Id.Split(TEXT("/"), &Group, &Entry))
		{
			Group = Id;
		}
		Permission = FName(TEXT("Content.") + Group);
	}
	else
	{
		if (Kind.Equals(TEXT("Data"), ESearchCase::IgnoreCase))
		{
			FString Container;
			FString Item;
			if (!Id.Split(TEXT("/"), &Container, &Item, ESearchCase::CaseSensitive, ESearchDir::FromEnd))
			{
				return false;
			}
			Id = MoveTemp(Container);
			DataId = FName(Item);
		}
		else if (!Kind.Equals(TEXT("Spawn"), ESearchCase::IgnoreCase) &&
		         !Kind.Equals(TEXT("Attach"), ESearchCase::IgnoreCase))
		{
			return false;
		}
		Permission = FName(TEXT("Patch.") + Id.Replace(TEXT("/"), TEXT(".")));
	}
	Key = FName(Kind + TEXT("/") + Id);
	return !Key.IsNone();
}
} // namespace

void FWorldState::Catalog(UModExtensionSubsystem& Extensions)
{
	ContentDigest = Extensions.GetGameplayDigest();
	auto Active = Extensions.GetPackageRevisions();
	if (!Revisions.OrderIndependentCompareEqual(Active))
	{
		Assets.Reset();
	}
	Revisions = MoveTemp(Active);
	Index.Reset();
	auto& Module = Loader::IModLoaderModule::Get();
	// Only the admitted World selection can publish content. A mount alone
	// does not prove admission. RequiredGrants were checked against the
	// effective session policy, including overrides of the loader policy.
	for (const auto& Revision : Revisions)
	{
		const auto Package = Module.PinMountedPackage(Revision.Key);
		if (!Package || Package->GetRevision() != Revision.Value)
		{
			continue;
		}
		const FString Root = Package->PackageRoot + TEXT("UMF/");
		for (FName Name : Package->PackageNames)
		{
			FString Path = Name.ToString();
			if (!Path.RemoveFromStart(Root, ESearchCase::IgnoreCase))
			{
				continue;
			}
			FName Key;
			FName DataId;
			FName Permission;
			if (ParsePath(MoveTemp(Path), Key, DataId, Permission) &&
			    Package->Extensions.RequiredGrants.Contains(Permission))
			{
				Index.FindOrAdd(Key).Add({Package->ModId, Name, DataId, Package->LoadRank});
			}
		}
	}
	GameplayDigest = ContentDigest;
	TArray<FString> Plan;
	for (auto& Pair : Index)
	{
		Pair.Value.Sort(
		    [](const FCandidate& A, const FCandidate& B)
		    {
			    if (A.Rank != B.Rank)
			    {
				    return A.Rank < B.Rank;
			    }
			    return A.ModId == B.ModId ? A.Package.LexicalLess(B.Package) : A.ModId < B.ModId;
		    });
		for (int32 Position = 0; Position < Pair.Value.Num(); ++Position)
		{
			const auto& Entry = Pair.Value[Position];
			Plan.Add(FString::Printf(TEXT("%s|%d|%d|%s"), *Pair.Key.ToString(), Position, Entry.Rank,
			                         *Entry.Package.ToString())
			             .ToLower());
		}
	}
	// Late registration order is local. Fingerprint the catalog both peers
	// may consume, never their actor creation order or transient instance names.
	if (!Plan.IsEmpty())
	{
		Plan.Sort();
		GameplayDigest = Loader::HashPackagePlan(GameplayDigest + TEXT("\n") + FString::Join(Plan, TEXT("\n")));
	}
}

UObject* FWorldState::Load(FName Package, bool bClass)
{
	if (!bReady || bClosed || Loading.Contains(Package))
	{
		return nullptr;
	}
	if (const auto* Existing = Assets.Find(Package))
	{
		return Existing->Get();
	}
	Loading.Add(Package);
	ON_SCOPE_EXIT
	{
		Loading.Remove(Package);
	};
	const FString LongName = Package.ToString();
	const FSoftObjectPath Path(LongName + TEXT(".") + FPackageName::GetShortName(LongName) +
	                           (bClass ? TEXT("_C") : TEXT("")));
	UObject* Asset = Path.TryLoad();
	auto* Extensions = World.IsValid() ? World->GetSubsystem<UModExtensionSubsystem>() : nullptr;
	if (!bReady || bClosed || !Extensions || !Extensions->IsReady())
	{
		return nullptr;
	}
	// Reject redirects outside the selected package and cache misses as well as hits.
	if (!IsValid(Asset) || FSoftObjectPath(Asset) != Path)
	{
		Asset = nullptr;
	}
	Assets.Add(Package, TStrongObjectPtr<UObject>(Asset));
	return Asset;
}

namespace
{
struct FSelection
{
	UObject* Asset = nullptr;
	FString ModId;
	TArray<FString> Candidates;
};

FSelection Select(FWorldState& State, FName Id, UClass* Type, UObject* Default)
{
	FSelection Result;
	Result.Asset = Default;
	if (!State.bReady || !State.World.IsValid())
	{
		return Result;
	}

	// Respect disabled entries and explicit winners for existing core slots.
	FString Group;
	FString Item;
	if (Id.ToString().Split(TEXT("/"), &Group, &Item))
	{
		auto* Extensions = State.World->GetSubsystem<UModExtensionSubsystem>();
		if (!Extensions || !Extensions->IsReady())
		{
			return Result;
		}
		auto Core = Extensions->ResolveContent(FName(Group), FName(Item));
		if (Core.Status != Extension::EContentStatus::Missing || !Core.Candidates.IsEmpty())
		{
			Result.Candidates = MoveTemp(Core.Candidates);
			if (Core.Status == Extension::EContentStatus::Disabled)
			{
				Result.Asset = nullptr;
			}
			else if (Core.Status == Extension::EContentStatus::Available)
			{
				auto* Asset = Core.Path.ResolveObject();
				if (IsValid(Asset) && Asset->IsA(Type))
				{
					Result.Asset = Asset;
					Result.ModId = MoveTemp(Core.ModId);
				}
			}
			return Result;
		}
	}

	const auto* Entries = State.Index.Find(FName(TEXT("Slots/") + Id.ToString()));
	if (!Entries)
	{
		return Result;
	}
	for (const auto& Entry : *Entries)
	{
		Result.Candidates.Add(Entry.ModId);
	}
	// Copy before loading. An asset's initialization can re-enter World teardown.
	const FCandidate Winner = (*Entries)[0];
	if (Entries->Num() > 1 && Winner.Rank == (*Entries)[1].Rank)
	{
		return Result;
	}
	UObject* Asset = State.Load(Winner.Package, false);
	if (IsValid(Asset) && Asset->IsA(Type))
	{
		Result.Asset = Asset;
		Result.ModId = Winner.ModId;
	}
	return Result;
}

bool SameTarget(const FSlotTarget& A, const FSlotTarget& B)
{
	return A.Address == B.Address && A.Owner == B.Owner && A.Property == B.Property && A.Name == B.Name &&
	       A.Index == B.Index;
}
} // namespace

/// The World owns the binding. Handle copies are weak observers.
struct FSlotBinding
{
	TWeakPtr<FWorldState> State;
	FSlotTarget Target;
	TWeakObjectPtr<UClass> Type;
	FName Id;
	FSlotUpdate Notify;
	TStrongObjectPtr<UObject> Original;
	TStrongObjectPtr<UObject> Selected;
	FString ModId;
	FString Revision;
	TArray<FString> Candidates;
	bool bRemoved = false;
	bool bReady = false;
	bool bPending = false;
	bool bWriting = false;

	bool Live() const
	{
		const auto Current = State.Pin();
		if (bRemoved || !Current || Current->bClosed || !Current->World.IsValid() || !Type.IsValid())
		{
			return false;
		}
		if (Target.Address)
		{
			return true;
		}
		UObject* Object = Target.Owner.Get();
		if (!Object)
		{
			return false;
		}
		const UWorld* OwnerWorld = Object->GetWorld();
		return !OwnerWorld || OwnerWorld == Current->World.Get();
	}

	bool Write(bool bDefault)
	{
		if (!Live() || bWriting)
		{
			return false;
		}
		TGuardValue<bool> Guard(bWriting, true);
		if (bDefault && Target.Restore)
		{
			return Target.Restore();
		}
		UObject* Value = bDefault ? Original.Get() : Selected.Get();
		return Target.Read() == Value || (Live() && Target.Write(Value));
	}

	void Resolve(FWorldState& WorldState)
	{
		if (!Live())
		{
			return;
		}
		const bool bNowReady = WorldState.bReady;
		auto Choice = Select(WorldState, Id, Type.Get(), Original.Get());
		// Synchronous asset loading can run user code and invalidate the owner.
		if (!Live() || bNowReady != WorldState.bReady)
		{
			return;
		}
		Candidates = MoveTemp(Choice.Candidates);
		FString NewRevision = WorldState.Revisions.FindRef(Choice.ModId);
		if (bReady == bNowReady && Choice.Asset == Selected.Get() && ModId == Choice.ModId && Revision == NewRevision)
		{
			return;
		}
		const bool bInitialDefault =
		    !bReady && Choice.Asset == Original.Get() && Choice.ModId.IsEmpty() && Target.Read() == Original.Get();
		bReady = bNowReady;
		Selected.Reset(Choice.Asset);
		ModId = MoveTemp(Choice.ModId);
		Revision = MoveTemp(NewRevision);
		if (Notify)
		{
			bPending = true;
		}
		else if (!bInitialDefault && Live())
		{
			Write(Selected.Get() == Original.Get() && ModId.IsEmpty());
		}
	}
};

void FWorldState::ResolveSlots()
{
	const auto Snapshot = Slots;
	for (const auto& Entry : Snapshot)
	{
		Entry->Resolve(*this);
	}
}

void FWorldState::TickSlots()
{
	if (bClosed || bDispatchingSlots || Slots.IsEmpty())
	{
		return;
	}
	TGuardValue<bool> Guard(bDispatchingSlots, true);
	// Snapshot only work that can invoke game code. A callback can remove
	// itself, replace another target or add a binding for the next tick.
	TArray<TSharedPtr<FSlotBinding>, TInlineAllocator<8>> Pending;
	Slots.RemoveAllSwap([](const auto& Entry) { return !Entry->Live(); });
	for (const auto& Entry : Slots)
	{
		if (Entry->bPending ||
		    (Entry->bReady && !Entry->Notify && Entry->Target.NeedsUpdate && Entry->Target.NeedsUpdate()))
		{
			Pending.Add(Entry);
		}
	}
	for (const auto& Entry : Pending)
	{
		if (!Entry->Live())
		{
			continue;
		}
		if (Entry->bPending)
		{
			Entry->bPending = false;
			Entry->Notify(FSlotHandle(Entry));
		}
		else if (!Entry->ModId.IsEmpty() || Entry->Selected.Get() != Entry->Original.Get())
		{
			Entry->Write(false);
		}
	}
}

void FWorldState::CloseSlots()
{
	for (const auto& Entry : Slots)
	{
		Entry->bRemoved = true;
	}
	Slots.Reset();
}

FSlotHandle RegisterSlot(FSlotTarget Target, UClass* Type, FName Id, FSlotUpdate Update)
{
	if (!IsInGameThread() || Id.IsNone() || !Type || !Target.Read || !Target.Write)
	{
		return {};
	}
	UObject* Owner = Target.Owner.Get();
	if (!Target.Address && (!Owner || Owner->IsTemplate()))
	{
		return {};
	}
	// Components supply their World. A plain reference has no UObject owner.
	UWorld* World = Owner ? Owner->GetWorld() : nullptr;
	if (!World && GEngine)
	{
		UWorld* PlayWorld = GWorld;
		World = GEngine->GetCurrentPlayWorld(PlayWorld && PlayWorld->IsGameWorld() ? PlayWorld : nullptr);
	}
	auto State = StateFor(World);
	if (!State || (!Target.Address && !Target.Owner.IsValid()))
	{
		return {};
	}
	auto Entry = MakeShared<FSlotBinding>();
	Entry->State = State;
	Entry->Id = Id;
	Entry->Type = Type;
	Entry->Target = MoveTemp(Target);
	Entry->Notify = MoveTemp(Update);
	Entry->Original.Reset(Entry->Target.Read());
	if (!Entry->Live())
	{
		return {};
	}

	const int32 Index =
	    State->Slots.IndexOfByPredicate([&Entry](const auto& Old) { return SameTarget(Old->Target, Entry->Target); });
	if (Index != INDEX_NONE)
	{
		auto Previous = State->Slots[Index];
		Previous->bRemoved = true;
		// Rebinding an already overridden target must not capture a Mod as
		// its new fallback. Restore callbacks may still be on the call stack.
		Entry->Original = Previous->Original;
		Entry->Target.Restore = Previous->Target.Restore;
		State->Slots.RemoveAtSwap(Index);
	}
	Entry->Selected = Entry->Original;
	State->Slots.Add(Entry);
	if (State->bReady)
	{
		Entry->Resolve(*State);
	}
	return FSlotHandle(Entry);
}

namespace
{
TSharedPtr<FSlotBinding> LiveBinding(const TWeakPtr<FSlotBinding>& Binding)
{
	if (IsInGameThread())
	{
		auto Entry = Binding.Pin();
		if (Entry && Entry->Live())
		{
			return Entry;
		}
	}
	return {};
}
} // namespace

UObject* FSlotHandle::Get() const
{
	const auto Entry = LiveBinding(Binding);
	return Entry ? Entry->Selected.Get() : nullptr;
}

UObject* FSlotHandle::GetDefault() const
{
	const auto Entry = LiveBinding(Binding);
	return Entry ? Entry->Original.Get() : nullptr;
}

UObject* FSlotHandle::GetApplied() const
{
	const auto Entry = LiveBinding(Binding);
	return Entry ? Entry->Target.Read() : nullptr;
}

FString FSlotHandle::GetModId() const
{
	const auto Entry = LiveBinding(Binding);
	return Entry ? Entry->ModId : FString();
}

TArray<FString> FSlotHandle::GetCandidates() const
{
	const auto Entry = LiveBinding(Binding);
	return Entry ? Entry->Candidates : TArray<FString>();
}

bool FSlotHandle::IsBound() const
{
	return LiveBinding(Binding).IsValid();
}

bool FSlotHandle::IsReady() const
{
	const auto Entry = LiveBinding(Binding);
	return Entry && Entry->bReady;
}

bool FSlotHandle::IsOverridden() const
{
	const auto Entry = LiveBinding(Binding);
	return Entry && !Entry->ModId.IsEmpty();
}

bool FSlotHandle::IsApplied() const
{
	const auto Entry = LiveBinding(Binding);
	return Entry && Entry->bReady && Entry->Target.Read() == Entry->Selected.Get();
}

bool FSlotHandle::Apply() const
{
	const auto Entry = LiveBinding(Binding);
	return Entry && Entry->Write(Entry->Selected.Get() == Entry->Original.Get() && Entry->ModId.IsEmpty());
}

bool FSlotHandle::ApplyDefault() const
{
	const auto Entry = LiveBinding(Binding);
	return Entry && Entry->Write(true);
}

bool FSlotHandle::RemoveBind()
{
	const auto Entry = LiveBinding(Binding);
	if (!Entry)
	{
		return false;
	}
	Entry->bRemoved = true;
	if (const auto State = Entry->State.Pin())
	{
		State->Slots.RemoveSingleSwap(Entry);
	}
	return true;
}
} // namespace Mod::Convenience
