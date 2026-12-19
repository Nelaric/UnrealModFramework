// Copyright (c) 2026 Nelaric Contributors
/** @file ModPackagePlan.cpp
 * @brief Order selected revisions while allowing mutual service bindings.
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
	// A preference within a host rank. These edges never contribute to Incoming.
	int32 PendingServices = 0;
	TArray<FString> ServiceConsumers;
};

bool MeetsService(const FMountedPackage& Provider, const FServiceDependency& Need)
{
	return Provider.Extensions.Provides.ContainsByPredicate(
	    [&Need](const FServiceOffer& Offer)
	    {
		    return Offer.Id == Need.Id && Offer.TypeId == Need.TypeId && Offer.Signature == Need.Signature &&
		           Offer.bGameInstance == Need.bGameInstance && Need.Versions.Contains(Offer.Version);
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
			const auto& First = *Candidates[Node.Candidate];
			if (!First.IsSameRevision(Package))
			{
				OutError = Package.ModId + (First.Version == Package.Version
				                                ? TEXT(": multiple eligible archives. Select an exact archive digest.")
				                                : TEXT(": multiple eligible revisions. Select an exact version."));
				return false;
			}
			continue;
		}
		Node.Candidate = Index;
	}
	TArray<FString> Required = Selection.Required.Array();
	for (const auto* Pins : {&Selection.Archives, &Selection.ExpectedArchives})
	{
		for (const auto& Archive : *Pins)
		{
			if (!Selection.Enabled || Selection.Enabled->Contains(Archive.Key))
			{
				Required.AddUnique(Archive.Key);
			}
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
	TMap<FName, FString> InterfaceSignatures;
	for (const FString& ModId : Ids)
	{
		auto& Node = Nodes.FindChecked(ModId);
		const auto& Package = *Candidates[Node.Candidate];
		const auto FindReference = [&](const FString& Id) -> const FMountedPackage*
		{
			const auto* Target = Nodes.Find(Id);
			return Target ? Candidates[Target->Candidate] : nullptr;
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
			if (Offer.Interface && InterfaceSignatures.FindOrAdd(Offer.TypeId, Offer.Signature) != Offer.Signature)
			{
				OutError = ModId + TEXT(": conflicting declarations for interface ") + Offer.TypeId.ToString();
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
				++Node.PendingServices;
				Nodes.FindChecked(Need.Provider).ServiceConsumers.Add(ModId);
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
		// Preserve the host's preferred rank and choose an available provider first within that rank.
		// A service cycle falls back to the first package-ready candidate. No service can be called
		// until the host has registered the entire scope.
		const FString* Next = nullptr;
		for (const FString& Id : Ids)
		{
			const auto& Candidate = Nodes.FindChecked(Id);
			if (Candidate.Incoming != 0)
			{
				continue;
			}
			if (Next && Rank(Id) != Rank(*Next))
			{
				break;
			}
			if (!Next || Candidate.PendingServices == 0)
			{
				Next = &Id;
			}
			if (Candidate.PendingServices == 0)
			{
				break;
			}
		}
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
		for (const FString& Consumer : Node.ServiceConsumers)
		{
			--Nodes.FindChecked(Consumer).PendingServices;
		}
		for (const FString& Dependent : Node.Dependents)
		{
			--Nodes.FindChecked(Dependent).Incoming;
		}
	}
	OutOrder = MoveTemp(Order);
	return true;
}
} // namespace Mod::Loader
