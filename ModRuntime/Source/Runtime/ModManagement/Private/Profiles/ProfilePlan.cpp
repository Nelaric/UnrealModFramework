// Copyright (c) 2026 Nelaric Contributors
/** @file ProfilePlan.cpp
 * @brief Selects version combinations for the ModManagement load plan.
 */
#include "ProfilePlan.h"

#include "Algo/Unique.h"
#include "ModArchiveInspection.h"

namespace Mod::Management::Profiles
{
FString ModKey(FGuid Guid)
{
	return Guid.ToString(EGuidFormats::Digits).ToLower();
}

bool IsNewer(const FString& Left, const FString& Right)
{
	// Package components can be wider than the platform's integer types.
	TArray<FString> A;
	TArray<FString> B;
	if (Left.ParseIntoArray(A, TEXT("."), false) != 3 || Right.ParseIntoArray(B, TEXT("."), false) != 3)
	{
		return Left.Compare(Right) > 0;
	}
	for (int32 Index = 0; Index < 3; ++Index)
	{
		if (A[Index].Len() != B[Index].Len())
		{
			return A[Index].Len() > B[Index].Len();
		}
		if (A[Index] != B[Index])
		{
			return A[Index].Compare(B[Index]) > 0;
		}
	}
	return false;
}

bool CanSelect(const FModInstallation& Installation, const Loader::FPackageSelection& Selection, bool bAllowLocal)
{
	if (!Installation.bManaged && !bAllowLocal)
	{
		return false;
	}
	if (Installation.bNative)
	{
		return false;
	}
	const FString Id = Installation.Guid.IsValid() ? ModKey(Installation.Guid) : Installation.ModId;
	return !Selection.Enabled || Selection.Enabled->Contains(Id);
}

const FPlanItem* FPlan::Find(const FString& Id) const
{
	return Items.FindByPredicate([&Id](const FPlanItem& Item) { return Item.Package.ModId == Id; });
}

TArray<FModInstallation> FPlan::Selected() const
{
	TArray<FModInstallation> Result;
	Result.Reserve(Items.Num());
	for (const FPlanItem& Item : Items)
	{
		Result.Add(Item.Installation);
	}
	return Result;
}

void FPlan::Narrow(Loader::FLoadPolicy& Policy) const
{
	auto& Enabled = Policy.Selection.Enabled.Emplace();
	for (const FPlanItem& Item : Items)
	{
		Policy.Selection.PreferredOrder.Add(Item.Package.ModId, Enabled.Num());
		Enabled.Add(Item.Package.ModId);
		// The host supplied any trusted pin. Our observation can only restrict the next read.
		Policy.Selection.ExpectedArchives.Add(Item.Package.ModId, Item.Package.ArchiveSha256);
		if (Item.Package.Guid.IsValid())
		{
			// Recheck the selected version when the loader opens the path.
			if (!Policy.Selection.Archives.Contains(Item.Package.ModId))
			{
				Policy.Selection.Archives.Add(Item.Package.ModId, Item.Package.Version);
			}
		}
	}
}

namespace
{
constexpr int32 MaxSelectedPackages = 128;
constexpr int32 MaxVersionTrials = 16384;

/// One choice per GUID. Legacy inputs stay separate for conflict checks.
struct FVersionGroup
{
	TArray<FPlanItem> Options;
};

bool PreferRelease(const FPlanItem& A, const FPlanItem& B)
{
	if (A.Package.Version != B.Package.Version)
	{
		return IsNewer(A.Package.Version, B.Package.Version);
	}
	if (A.Installation.bManaged != B.Installation.bManaged)
	{
		return A.Installation.bManaged;
	}
	return A.Installation.Path.Compare(B.Installation.Path, ESearchCase::CaseSensitive) < 0;
}

bool AllowsProvider(const Loader::FMountedPackage& Consumer, const Loader::FMountedPackage& Provider)
{
	if (Consumer.Extensions.IncompatibleMods.Contains(Provider.ModId))
	{
		return false;
	}
	for (const auto& Need : Consumer.Extensions.Mods)
	{
		if (Need.bRequired && Need.ModId == Provider.ModId && !Need.Versions.Contains(Provider.Version))
		{
			return false;
		}
	}
	return true;
}

/** @brief Tries newest releases first, pruning incompatible prefixes.
 * @details Each trial references immutable options until resolution
 * completes. The loader remains authoritative for services and cycles.
 */
struct FVersionSearch
{
	explicit FVersionSearch(const Loader::FPackageSelection& InSelection) : Selection(InSelection)
	{
	}

	const Loader::FPackageSelection& Selection;
	TArray<FVersionGroup> Groups;
	TArray<const FPlanItem*> Chosen;
	TArray<int32> Order;
	FString Error;
	int32 Trials = 0;

	bool Accepts(const Loader::FMountedPackage& Candidate)
	{
		for (const auto* Existing : Chosen)
		{
			const auto& Other = Existing->Package;
			if (!AllowsProvider(Other, Candidate) || !AllowsProvider(Candidate, Other))
			{
				Error = TEXT("Incompatible package selections: ") + Other.ModId + TEXT(" and ") + Candidate.ModId;
				return false;
			}
		}
		return true;
	}

	bool Search()
	{
		if (Chosen.Num() == Groups.Num())
		{
			TArray<const Loader::FMountedPackage*> Packages;
			for (const auto* Item : Chosen)
			{
				Packages.Add(&Item->Package);
			}
			return Loader::ResolvePackageOrder(Packages, Selection, Order, Error);
		}
		for (const auto& Option : Groups[Chosen.Num()].Options)
		{
			if (++Trials > MaxVersionTrials)
			{
				Error = TEXT("Too many version combinations. Pin releases to narrow the selection.");
				return false;
			}
			if (!Accepts(Option.Package))
			{
				continue;
			}
			Chosen.Add(&Option);
			if (Search())
			{
				return true;
			}
			Chosen.Pop(EAllowShrinking::No);
		}
		return false;
	}
};

bool ApplyLocks(const FModProfile& Profile, Loader::FPackageSelection& Selection, FString& Error)
{
	if (!Distribution::GetSettings().bEnableVersionManagement)
	{
		return true;
	}
	for (const auto& Entry : Profile.Mods)
	{
		if (!Entry.bEnabled || Entry.PinnedVersion.IsEmpty())
		{
			continue;
		}
		const FString Id = ModKey(Entry.Guid);
		const FString* HostLock = Selection.Archives.Find(Id);
		// Exact host SHA-256 pins stay in force. The profile version is checked against the inspected file.
		if (HostLock && !HostLock->Contains(TEXT(".")))
		{
			Selection.Required.Add(Id);
			continue;
		}
		if (HostLock && *HostLock != Entry.PinnedVersion)
		{
			Error = Id + TEXT(": profile version conflicts with the host lock.");
			return false;
		}
		Selection.Required.Add(Id);
		Selection.Archives.Add(Id, Entry.PinnedVersion);
	}
	return true;
}

bool CollectOptions(const TArray<FModInstallation>& Installed, const FModProfile& Profile, FVersionSearch& Search)
{
	const bool bAllowLocal = Distribution::GetSettings().bEnableLocalModPlacement;
	TMap<FGuid, int32> ByGuid;
	for (const auto& Installation : Installed)
	{
		if (!CanSelect(Installation, Search.Selection, bAllowLocal))
		{
			continue;
		}
		const FGuid Guid = Installation.Guid;
		if (Guid.IsValid())
		{
			const auto* Entry = FindEntry(Profile, Guid);
			const auto* Lock = Search.Selection.Archives.Find(ModKey(Guid));
			const bool bVersionPin = Lock && Lock->Contains(TEXT("."));
			const bool bProfilePin =
			    Entry && Distribution::GetSettings().bEnableVersionManagement && !Entry->PinnedVersion.IsEmpty();
			if (!(Entry ? Entry->bEnabled : Profile.bEnableByDefault) ||
			    (bVersionPin && *Lock != Installation.Version) ||
			    (bProfilePin && Entry->PinnedVersion != Installation.Version))
			{
				continue;
			}
		}

		// The path may have changed since discovery. Never mount metadata
		// from a different installation under the user's saved choice.
		auto Inspected = Loader::InspectArchive(Installation.Path);
		if (!Inspected.IsSuccess() || Inspected.Package.Guid != Guid ||
		    Inspected.Package.Version != Installation.Version || Inspected.Package.ModId != Installation.ModId ||
		    Inspected.Package.ArchiveSha256 != Installation.ArchiveSha256)
		{
			Search.Error = Installation.Name + TEXT(": archive unavailable or changed. ") + Inspected.Detail;
			return false;
		}
		if (!Inspected.Package.MatchesSelection(Search.Selection))
		{
			continue;
		}
		const int32* Existing = Guid.IsValid() ? ByGuid.Find(Guid) : nullptr;
		const int32 Index = Existing ? *Existing : Search.Groups.AddDefaulted();
		if (Search.Groups.Num() > MaxSelectedPackages)
		{
			Search.Error = TEXT("The selection exceeds the loader's package limit.");
			return false;
		}
		if (Guid.IsValid() && !Existing)
		{
			ByGuid.Add(Guid, Index);
		}
		Search.Groups[Index].Options.Add(FPlanItem{Installation, MoveTemp(Inspected.Package)});
	}
	return true;
}
} // namespace

FModManagementResult Resolve(const TArray<FModInstallation>& Installed, const FModProfile& Profile,
                             const Loader::FPackageSelection& Host, FPlan& OutPlan)
{
	OutPlan.Items.Reset();
	Loader::FPackageSelection Selection = Host;
	for (const auto& Entry : Profile.Mods)
	{
		if (Entry.Order != INDEX_NONE)
		{
			Selection.PreferredOrder.Add(ModKey(Entry.Guid), Entry.Order);
		}
	}
	FVersionSearch Search{Selection};
	if (!ApplyLocks(Profile, Selection, Search.Error) || !CollectOptions(Installed, Profile, Search))
	{
		return {EModManagementStatus::InvalidPlan, MoveTemp(Search.Error)};
	}
	for (auto& Group : Search.Groups)
	{
		Group.Options.Sort(PreferRelease);
		// Keep the preferred path to identical bytes. A version number cannot
		// disambiguate different archives, even for a managed installation.
		for (int32 Index = Group.Options.Num() - 1; Index > 0; --Index)
		{
			const auto& Current = Group.Options[Index].Package;
			const auto& Other = Group.Options[Index - 1].Package;
			if (Current.Version == Other.Version && !Current.IsSameRevision(Other))
			{
				return {EModManagementStatus::InvalidPlan,
				        Current.ModId + TEXT(": multiple eligible archives. Select an exact archive digest.")};
			}
		}
		Group.Options.SetNum(
		    Algo::UniqueBy(Group.Options, [](const FPlanItem& Item) -> const FString& { return Item.Package.Version; }),
		    EAllowShrinking::No);
	}
	// Fix single-version packages first so their constraints prune later
	// branches. Canonical ID breaks ties independently of discovery order.
	Search.Groups.Sort(
	    [](const FVersionGroup& A, const FVersionGroup& B)
	    {
		    return A.Options.Num() == B.Options.Num() ? A.Options[0].Package.ModId < B.Options[0].Package.ModId
		                                              : A.Options.Num() < B.Options.Num();
	    });
	if (!Search.Search())
	{
		return {EModManagementStatus::InvalidPlan, MoveTemp(Search.Error)};
	}
	for (int32 Index : Search.Order)
	{
		OutPlan.Items.Add(*Search.Chosen[Index]);
	}
	return {};
}
} // namespace Mod::Management::Profiles
