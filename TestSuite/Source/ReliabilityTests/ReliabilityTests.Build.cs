// Copyright (c) 2026 Nelaric Contributors
using UnrealBuildTool;

public class ReliabilityTests : ModuleRules
{
	public ReliabilityTests(ReadOnlyTargetRules Target)
		: base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
		PrivateDependencyModuleNames.Add("Core");
		if (Target.Type == TargetType.Game)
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
