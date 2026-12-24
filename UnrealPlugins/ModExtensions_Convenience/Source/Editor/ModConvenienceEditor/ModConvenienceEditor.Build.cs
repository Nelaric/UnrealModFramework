// Copyright (c) 2026 Nelaric Contributors
using UnrealBuildTool;

/// <summary>Supplies the Blueprint member picker for content slot bindings.</summary>
public class ModConvenienceEditor : ModuleRules
{
	public ModConvenienceEditor(ReadOnlyTargetRules Target)
		: base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
		PrivateDependencyModuleNames.AddRange(
			new[]
			{
				"BlueprintGraph",
				"Core",
				"CoreUObject",
				"Engine",
				"GraphEditor",
				"ModConvenience",
				"Slate",
				"SlateCore",
				"UnrealEd",
			}
		);
	}
}
