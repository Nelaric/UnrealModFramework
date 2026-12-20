// Copyright (c) 2026 Nelaric Contributors
using UnrealBuildTool;

/// <summary>Runtime dependencies for ModContentBuilder. All content production paths support cooked games.</summary>
public class ModContentBuilder : ModuleRules
{
	public ModContentBuilder(ReadOnlyTargetRules Target)
		: base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
		PublicDependencyModuleNames.AddRange(new[] { "Core", "CoreUObject", "ModContentFormat" });
		PrivateDependencyModuleNames.AddRange(
			new[]
			{
				"Engine",
				"AssetRegistry",
				"Projects",
				"RHI",
				"RenderCore",
				"ImageCore",
				"PhysicsCore",
				"Chaos",
				"AudioPlatformConfiguration",
				"AudioExtensions",
				"libOpus",
				"ModContentCache",
			}
		);
	}
}
