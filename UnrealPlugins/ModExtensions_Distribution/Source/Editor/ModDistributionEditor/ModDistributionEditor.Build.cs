// Copyright (c) 2026 Nelaric Contributors
using UnrealBuildTool;

public class ModDistributionEditor : ModuleRules
{
	public ModDistributionEditor(ReadOnlyTargetRules Target)
		: base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
		PrivateDependencyModuleNames.AddRange(
			new[]
			{
				"Core",
				"CoreUObject",
				"Engine",
				"ModDistribution",
				"ModFrameworkEditor",
				"PropertyEditor",
				"Slate",
				"SlateCore",
			}
		);
	}
}
