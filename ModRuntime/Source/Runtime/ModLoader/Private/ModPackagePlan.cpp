// Copyright (c) 2026 Nelaric Contributors
/** @file ModPackagePlan.cpp
 * @brief Selects unique package revisions and resolves the service and
 * package dependency graph.
 */
#include "ModLoader.h"

namespace Mod::Loader
{
namespace
{
/// A selected package and its unprocessed dependency edges.
struct FPackageNode
{
	int32 Candidate = INDEX_NONE;
	int32 Incoming = 0;
	TArray<FString> Dependents;
};

bool MeetsService(const FMountedPackage& Provider, const FServiceDependency& Need)
{
	if (!Provider.Guid.IsValid() && Provider.Extensions.SchemaVersion == 1)
	{
		// Legacy manifests declare services during World registration.
		return true;
	}
	return Provider.Extensions.Provides.ContainsByPredicate(
	    [&Need](const FServiceOffer& Offer)
	    {
		    return Offer.Id == Need.Id && Offer.TypeId == Need.TypeId && Offer.Signature == Need.Signature &&
		           Need.Versions.Contains(Offer.Version);
	    });
}
} // namespace

bool ResolvePackageOrder(TConstArrayView<const FMountedPackage*> Candidates, const FPackageSelection& Selection,
                         TArray<int32>& OutOrder, FString& OutError)
{
	OutOrder.Reset();
	OutError.Reset();
	TMap<FString, FPackageNode> Nodes;
	for (int32 Index = 0; Index < Candidates.Num(); ++Index)
	{
		const auto& Package = *Candidates[Index];
		if (!Package.MatchesSelection(Selection))
		{
			continue;
		}
		auto& Node = Nodes.FindOrAdd(Package.ModId);
		if (Node.Candidate != INDEX_NONE)
		{
			if (!Candidates[Node.Candidate]->IsSameRevision(Package))
			{
				OutError =
				    Package.ModId + (Package.Guid.IsValid()
				                         ? TEXT(": multiple eligible revisions. Select an exact version.")
				                         : TEXT(": multiple eligible archives. Select an exact archive digest."));
				return false;
			}
			continue;
		}
		Node.Candidate = Index;
	}
	TArray<FString> Required = Selection.Required.Array();
	for (const auto& Archive : Selection.Archives)
	{
		if (!Selection.Enabled || Selection.Enabled->Contains(Archive.Key))
		{
			Required.AddUnique(Archive.Key);
		}
	}
	Required.Sort();
	for (const FString& ModId : Required)
	{
		if (!Nodes.Contains(ModId))
		{
			OutError = ModId + TEXT(": the required archive is unavailable or excluded.");
			return false;
		}
	}
	TArray<FString> Ids;
	Nodes.GetKeys(Ids);
	const auto Rank = [&](const FString& Id)
	{
		const int32* Preferred = Selection.PreferredOrder.Find(Id);
		return Preferred ? *Preferred : Candidates[Nodes.FindChecked(Id).Candidate]->LoadRank;
	};
	// The topological pass still requires zero incoming edges before selecting a package.
	Ids.Sort(
	    [&Rank](const FString& A, const FString& B)
	    {
		    const int32 Left = Rank(A);
		    const int32 Right = Rank(B);
		    return Left != Right ? Left < Right : A < B;
	    });
	TMap<FName, FString> Providers;
	for (const FString& ModId : Ids)
	{
		auto& Node = Nodes.FindChecked(ModId);
		const auto& Package = *Candidates[Node.Candidate];
		// A legacy plugin can have a name that looks like a GUID. Such a
		// name cannot satisfy a schema 3 reference to a GUID-bearing package.
		const auto FindReference = [&](const FString& Id) -> const FMountedPackage*
		{
			const auto* Target = Nodes.Find(Id);
			if (!Target)
			{
				return nullptr;
			}
			const auto* Referenced = Candidates[Target->Candidate];
			return Package.Guid.IsValid() && !Referenced->Guid.IsValid() ? nullptr : Referenced;
		};
		for (const FString& Other : Package.Extensions.IncompatibleMods)
		{
			if (FindReference(Other))
			{
				OutError = ModId + TEXT(": incompatible with ") + Other;
				return false;
			}
		}
		for (const FServiceOffer& Offer : Package.Extensions.Provides)
		{
			if (const FString* Previous = Providers.Find(Offer.Id))
			{
				OutError = Offer.Id.ToString() + TEXT(": multiple providers: ") + *Previous + TEXT(", ") + ModId;
				return false;
			}
			Providers.Add(Offer.Id, ModId);
		}
		TSet<FString> Dependencies;
		for (const FModDependency& Need : Package.Extensions.Mods)
		{
			const auto* Provider = FindReference(Need.ModId);
			if (Provider && Need.Versions.Contains(Provider->Version))
			{
				Dependencies.Add(Need.ModId);
			}
			else if (Need.bRequired)
			{
				OutError = ModId + TEXT(": missing or incompatible dependency ") + Need.ModId;
				return false;
			}
		}
		for (const FServiceDependency& Need : Package.Extensions.Services)
		{
			const auto* Provider = FindReference(Need.Provider);
			if (Provider && MeetsService(*Provider, Need))
			{
				Dependencies.Add(Need.Provider);
			}
			else if (Need.bRequired)
			{
				OutError = ModId + TEXT(": missing or incompatible service ") + Need.Id.ToString() + TEXT(" from ") +
				           Need.Provider;
				return false;
			}
		}
		Node.Incoming = Dependencies.Num();
		for (const FString& Dependency : Dependencies)
		{
			Nodes.FindChecked(Dependency).Dependents.Add(ModId);
		}
	}

	TArray<int32> Order;
	Order.Reserve(Ids.Num());
	while (Order.Num() < Ids.Num())
	{
		const FString* Next =
		    Ids.FindByPredicate([&Nodes](const FString& Id) { return Nodes.FindChecked(Id).Incoming == 0; });
		if (!Next)
		{
			TArray<FString> Unresolved;
			for (const FString& Id : Ids)
			{
				if (Nodes.FindChecked(Id).Incoming > 0)
				{
					Unresolved.Add(Id);
				}
			}
			OutError = TEXT("Package dependency cycle affects: ") + FString::Join(Unresolved, TEXT(", "));
			return false;
		}
		auto& Node = Nodes.FindChecked(*Next);
		Order.Add(Node.Candidate);
		Node.Incoming = -1;
		for (const FString& Dependent : Node.Dependents)
		{
			--Nodes.FindChecked(Dependent).Incoming;
		}
	}
	OutOrder = MoveTemp(Order);
	return true;
}
} // namespace Mod::Loader
