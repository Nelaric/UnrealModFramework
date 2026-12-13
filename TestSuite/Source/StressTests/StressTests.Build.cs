// Copyright (c) 2026 Nelaric Contributors
using UnrealBuildTool;

public class StressTests : ModuleRules
{
	public StressTests(ReadOnlyTargetRules Target)
		: base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
		PrivateDependencyModuleNames.Add("Core");
		if (Target.Type == TargetType.Editor)
		{
			PrivateDependencyModuleNames.AddRange(
				new[]
				{
					"CoreUObject",
					"Engine",
					"Common",
					"Infrastructure",
					"ModAPI",
					"ModEnv",
					"ModLoader",
					"ExportMetadata",
				}
			);
		}
	}
}
