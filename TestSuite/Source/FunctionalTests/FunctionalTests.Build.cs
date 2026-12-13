// Copyright (c) 2026 Nelaric Contributors
using UnrealBuildTool;

public class FunctionalTests : ModuleRules
{
	public FunctionalTests(ReadOnlyTargetRules Target)
		: base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
		PrivateDependencyModuleNames.AddRange(
			new[] { "Core", "CoreUObject", "Engine", "Infrastructure", "ModAPI", "ModEnv", "ModLoader", "Common" }
		);
		if (Target.Type == TargetType.Editor)
		{
			PrivateDependencyModuleNames.Add("ExportMetadata");
		}
	}
}
