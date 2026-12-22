// Copyright (c) 2026 Nelaric Contributors
#include "ModContentSlot.h"

#include "ConvenienceWorld.h"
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
	Index.Reset();
	auto& Module = Loader::IModLoaderModule::Get();
	// Only the admitted World selection can publish content. A mount alone
	// does not prove admission. RequiredGrants were checked against the
	// effective session policy, including overrides of the loader policy.
	for (const auto& Revision : Extensions.GetPackageRevisions())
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
	GameplayDigest = Extensions.GetGameplayDigest();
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

FName AssetId(const UObject* Asset)
{
	if (!IsInGameThread() || !IsValid(Asset))
	{
		return NAME_None;
	}
	FString Name = Asset->GetOutermost()->GetName();
	if (!Name.RemoveFromStart(TEXT("/Game/")))
	{
		Name.RemoveFromStart(TEXT("/"));
	}
	return FName(Name);
}

FSelection Select(const UObject* Context, FName Id, UClass* Type, UObject* Default, bool bDescribe)
{
	FSelection Result;
	Result.Asset = Default;
	auto State = StateFor(Context);
	if (!State || !State->bReady || Id.IsNone())
	{
		return Result;
	}

	// Respect disabled entries and explicit winners for existing core slots.
	FString Group;
	FString Item;
	if (Id.ToString().Split(TEXT("/"), &Group, &Item))
	{
		auto* Extensions = State->World->GetSubsystem<UModExtensionSubsystem>();
		auto Core = Extensions->ResolveContent(FName(Group), FName(Item));
		if (Core.Status != Extension::EContentStatus::Missing || !Core.Candidates.IsEmpty())
		{
			if (bDescribe)
			{
				Result.Candidates = MoveTemp(Core.Candidates);
			}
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

	const auto* Entries = State->Index.Find(FName(TEXT("Slots/") + Id.ToString()));
	if (!Entries)
	{
		return Result;
	}
	if (bDescribe)
	{
		for (const auto& Entry : *Entries)
		{
			Result.Candidates.Add(Entry.ModId);
		}
	}
	// Copy before loading. An asset's initialization can re-enter World teardown.
	const FCandidate Winner = (*Entries)[0];
	if (Entries->Num() > 1 && Winner.Rank == (*Entries)[1].Rank)
	{
		return Result;
	}
	UObject* Asset = State->Load(Winner.Package, false);
	if (IsValid(Asset) && Asset->IsA(Type))
	{
		Result.Asset = Asset;
		Result.ModId = Winner.ModId;
	}
	return Result;
}
} // namespace Mod::Convenience
