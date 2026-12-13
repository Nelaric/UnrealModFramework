// Copyright (c) 2026 Nelaric Contributors
using UnrealBuildTool;

public class IntegrationTests : ModuleRules
{
	public IntegrationTests(ReadOnlyTargetRules Target)
		: base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
		PrivateDependencyModuleNames.Add("Core");
		if (Target.Type == TargetType.Editor)
		{
			PrivateDependencyModuleNames.AddRange(
				new[] { "CoreUObject", "Engine", "BlueprintGraph", "Infrastructure", "KismetCompiler", "UnrealEd" }
			);
			PrivateDependencyModuleNames.AddRange(
				new[] { "Common", "ModAPI", "ModEnv", "ModLoader", "ExportMetadata" }
			);
		}
	}
}
