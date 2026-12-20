// Copyright (c) 2026 Nelaric Contributors
/** @file ModNiagaraTemplates.h
 * @brief Shares the installed GPU system inventory between the SDK and cook.
 */
#pragma once

#include "AssetRegistry/ARFilter.h"
#include "AssetRegistry/AssetData.h"
#include "AssetRegistry/IAssetRegistry.h"
#include "Material/ModMaterialRoots.h"

/// Discovery of shader owners in already enabled runtime plugins.
namespace ModContent::NiagaraIR
{
/// Maximum number of additional systems shared by one host.
inline constexpr int32 MaxSharedSystems = 64;

/** @brief Collects eligible systems without loading or enabling Niagara.
 * @param Registry Installed editor asset registry.
 * @param Shared Receives systems automatically included in the host cook.
 * @param Other Receives other installed candidates for exact-name imports.
 * @details Never widens template discovery to private game or Mod paths.
 * The common inventory is sorted before applying the load budget.
 */
inline void DiscoverSystems(IAssetRegistry& Registry, TArray<FAssetData>& Shared, TArray<FAssetData>& Other)
{
	Shared.Reset();
	Other.Reset();
	const TArray<FString> Roots = MaterialIR::TemplateRoots();
	Registry.ScanPathsSynchronous(Roots, false);
	FARFilter Filter;
	Filter.ClassPaths.Add(FTopLevelAssetPath(TEXT("/Script/Niagara.NiagaraSystem")));
	for (const FString& Root : Roots)
	{
		Filter.PackagePaths.Add(FName(*Root));
	}
	Filter.bRecursivePaths = true;
	Filter.bIncludeOnlyOnDiskAssets = true;
	Filter.WithoutPackageFlags = PKG_EditorOnly | PKG_UncookedOnly | PKG_Developer | PKG_NotExternallyReferenceable |
	                             PKG_AccessSpecifierEpicInternal | PKG_TransientFlags | PKG_PlayInEditor |
	                             PKG_ServerSideOnly | PKG_ContainsNoAsset;
	TArray<FAssetData> Assets;
	Registry.GetAssets(Filter, Assets);
	Assets.Sort([](const FAssetData& A, const FAssetData& B) { return A.PackageName.LexicalLess(B.PackageName); });
	for (const FAssetData& Asset : Assets)
	{
		const FString Name = Asset.PackageName.ToString();
		if (!Asset.IsTopLevelAsset() || Asset.IsRedirector() || !MaterialIR::IsTemplatePackage(Name, Roots) ||
		    !Name.EndsWith(TEXT("/") + Asset.AssetName.ToString()))
		{
			continue;
		}
		// Only stock runtime systems in shared roots are extra cook inputs.
		// A project's unrelated plugin effects keep their normal cook rules.
		FString GPU;
		const bool bStock = Name.StartsWith(TEXT("/Niagara/")) || Name.StartsWith(TEXT("/NiagaraFluids/")) ||
		                    Name.StartsWith(TEXT("/Engine/"));
		if (bStock && Shared.Num() < MaxSharedSystems && Asset.GetTagValue(TEXT("HasGPUEmitter"), GPU) &&
		    GPU.Equals(TEXT("True"), ESearchCase::IgnoreCase))
		{
			// A stock effect can still depend on an editor gizmo. Don't
			// add such imports to the cook or offer the effect as a shader owner.
			using namespace UE::AssetRegistry;
			TArray<FName> Dependencies;
			Registry.GetDependencies(Asset.PackageName, Dependencies, EDependencyCategory::Package,
			                         EDependencyQuery::Hard | EDependencyQuery::Game);
			if (Dependencies.ContainsByPredicate(
			        [&Roots](FName Dependency)
			        {
				        const FString Path = Dependency.ToString();
				        return !Path.StartsWith(TEXT("/Script/")) && !MaterialIR::IsTemplatePackage(Path, Roots);
			        }))
			{
				continue;
			}
			Shared.Add(Asset);
		}
		else
		{
			Other.Add(Asset);
		}
	}
}
} // namespace ModContent::NiagaraIR
