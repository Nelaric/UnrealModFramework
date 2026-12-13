// Copyright (c) 2026 Nelaric Contributors
using UnrealBuildTool;

public class PerformanceTests : ModuleRules
{
	public PerformanceTests(ReadOnlyTargetRules Target)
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
					"Infrastructure",
					"ModAPI",
					"ModEnv",
					"ModLoader",
					"Common",
					"ExportMetadata",
				}
			);
		}
	}
}
