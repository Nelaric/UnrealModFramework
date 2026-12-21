// Copyright (c) 2026 Nelaric Contributors
using UnrealBuildTool;

/// <summary>Runtime dependencies for ModContentWriter. All content production paths support cooked games.</summary>
public class ModContentWriter : ModuleRules
{
	public ModContentWriter(ReadOnlyTargetRules Target)
		: base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
		PublicDependencyModuleNames.AddRange(new[] { "Core", "CoreUObject", "ModContentFormat", "ModContentBuilder" });
		PrivateDependencyModuleNames.AddRange(
			new[] { "Engine", "AssetRegistry", "ModContentCache", "PakFile", "RenderCore", "RHI" }
		);
		var inputs = new ModContentBuildInputs(
			this,
			Target,
			"ModContentWriter.Build.cs",
			"Public",
			"Private/ModContentWriter.cpp",
			"../ModContentFormat/Public/ModPortableContent.h",
			"../ModContentFormat/Public/ModPortableDependencies.h",
			"../ModContentBuilder/Public/ModResourceGraph.h",
			"../ModContentFormat/Public/Font/ModFontFaceFormat.h"
		);
		foreach (string backend in new[] { "Legacy", "Zen" })
		{
			string package = $"Private/Package/Mod{backend}Writer";
			inputs.Define(
				$"UMF_{backend.ToUpperInvariant()}_PACKAGE_WRITER",
				"Private/Package/ModPackageCache.cpp",
				"../ModContentCache/Public/ModDerivedData.h",
				"Private/Containers/ModIoStoreWriter.h",
				"Private/Package/ModPackageCache.h",
				"Private/Package/ModPackageLinker.cpp",
				"Private/Package/ModPackageLinker.h",
				package + ".cpp",
				package + ".h"
			);
		}
		inputs.Define(
			"UMF_PAK_WRITER",
			"Private/Registry",
			"Private/Containers/ModPakWriter.cpp",
			"Private/Containers/ModPakWriter.h"
		);
		// An IoStore installation writes a Pak alongside its .utoc and .ucas.
		inputs.Define("UMF_IOSTORE_WRITER", "Private/Registry", "Private/Containers");
	}
}
