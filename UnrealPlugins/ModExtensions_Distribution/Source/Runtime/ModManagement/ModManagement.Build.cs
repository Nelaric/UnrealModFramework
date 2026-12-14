// Copyright (c) 2026 Nelaric Contributors
// Module rules for installation, profile selection and game-facing distribution operations.
using UnrealBuildTool;

public class ModManagement : ModuleRules
{
	public ModManagement(ReadOnlyTargetRules Target)
		: base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
		PublicDependencyModuleNames.AddRange(
			new[] { "Core", "CoreUObject", "Engine", "ModLoader", "ModEnv", "ModDistribution" }
		);
		PrivateDependencyModuleNames.AddRange(new[] { "CoreOnline", "HAL", "HTTP", "Json", "JsonUtilities" });
		if (Target.Platform.IsInGroup(UnrealPlatformGroup.Apple))
		{
			PublicFrameworks.Add("Foundation");
		}
	}
}
