// Copyright (c) 2026 Nelaric Contributors
/** @file ModMaterialRoots.h
 * @brief Limits material imports to installed asset mount points.
 */
#pragma once

#include "Interfaces/IPluginManager.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "PluginDescriptor.h"

/// Asset namespaces eligible for host material programs.
namespace ModContent::MaterialIR
{
/** @brief Collects the mounted engine and runtime plugin roots.
 * @pre Must run on the game thread after plugin discovery.
 * @validation A mounted plugin must own the content directory used by
 * the package system. Mods and editor-only plugins are excluded.
 * @return Sorted long package roots without a trailing slash.
 */
inline TArray<FString> TemplateRoots()
{
	TArray<FString> Roots{TEXT("/Engine")};
	for (const auto& Plugin : IPluginManager::Get().GetEnabledPluginsWithContent())
	{
		if (!Plugin->IsMounted() || Plugin->GetType() == EPluginType::Mod)
		{
			continue;
		}
		const auto& Modules = Plugin->GetDescriptor().Modules;
		if (!Modules.IsEmpty() &&
		    !Modules.ContainsByPredicate(
		        [](const FModuleDescriptor& Module)
		        {
			        return Module.Type == EHostType::Runtime || Module.Type == EHostType::RuntimeNoCommandlet ||
			               Module.Type == EHostType::RuntimeAndProgram || Module.Type == EHostType::CookedOnly ||
			               Module.Type == EHostType::ClientOnly || Module.Type == EHostType::ClientOnlyNoCommandlet;
		        }))
		{
			continue;
		}

		const FString Mount = Plugin->GetMountedAssetPath();
		if (!Mount.EndsWith(TEXT("/")) || !FPackageName::MountPointExists(Mount))
		{
			continue;
		}
		FString Mounted = FPackageName::GetContentPathForPackageRoot(Mount);
		FString Expected = Plugin->GetContentDir();
		FPaths::NormalizeDirectoryName(Mounted);
		FPaths::NormalizeDirectoryName(Expected);
		if (!Mounted.IsEmpty() && FPaths::IsSamePath(Mounted, Expected))
		{
			Roots.AddUnique(Mount.LeftChop(1));
		}
	}
	Roots.Sort();
	return Roots;
}

/** @brief Selects a persistent asset under an approved root.
 * @param Package Long package name without an object or subobject suffix.
 * @param Roots Approved engine and plugin roots from TemplateRoots.
 * @return Whether this package has a runtime asset namespace.
 */
inline bool IsTemplatePackage(const FString& Package, const TArray<FString>& Roots)
{
	if (!Package.StartsWith(TEXT("/")) || Package.StartsWith(TEXT("/Mod_")) || Package.StartsWith(TEXT("/Game/")) ||
	    Package.StartsWith(TEXT("/Engine/Editor")) || Package.StartsWith(TEXT("/Engine/VREditor")) ||
	    Package.Contains(TEXT("/Editor/")) || Package.Contains(TEXT("/Developers/")) ||
	    Package.Contains(TEXT("/Transient/")))
	{
		return false;
	}
	const int32 End = Package.Find(TEXT("/"), ESearchCase::CaseSensitive, ESearchDir::FromStart, 1);
	return End > 1 && Roots.ContainsByPredicate(
	                      [&](const FString& Root)
	                      { return Root.Len() == End && Package.StartsWith(Root, ESearchCase::IgnoreCase); });
}
} // namespace ModContent::MaterialIR
