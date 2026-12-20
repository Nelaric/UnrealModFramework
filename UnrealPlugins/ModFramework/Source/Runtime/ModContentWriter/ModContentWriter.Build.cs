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
	}
}
