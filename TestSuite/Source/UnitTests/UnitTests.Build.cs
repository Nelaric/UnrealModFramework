// Copyright (c) 2026 Nelaric Contributors
using System.Linq;
using UnrealBuildTool;

public class UnitTests : ModuleRules
{
	public UnitTests(ReadOnlyTargetRules Target)
		: base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
		PrivateDependencyModuleNames.Add("Core");
		if (Target.Type == TargetType.Editor)
		{
			PrivateDependencyModuleNames.AddRange(
				new[] { "CoreUObject", "Engine", "Common", "HAL", "Infrastructure", "ModAPI", "ModEnv", "ModLoader" }
			);
			// The isolated Blueprint authoring host deliberately installs only ModFramework.
			if (
				Target.ProjectFile != null
				&& ProjectDescriptor
					.FromFile(Target.ProjectFile)
					.Plugins?.Any(plugin => plugin.Name == "ModExtensions_Convenience" && plugin.bEnabled) == true
			)
			{
				PrivateDefinitions.Add("UMF_TEST_CONTENT_SLOTS=1");
				PrivateDependencyModuleNames.AddRange(
					new[] { "ModConvenience", "ModConvenienceEditor", "BlueprintGraph", "UMG", "SlateCore" }
				);
			}
		}
	}
}
