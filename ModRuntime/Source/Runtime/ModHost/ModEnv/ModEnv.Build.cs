// Copyright (c) 2026 Nelaric Contributors
using UnrealBuildTool;

public class ModEnv : ModuleRules
{
	public ModEnv(ReadOnlyTargetRules Target)
		: base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
		PublicDependencyModuleNames.AddRange(new[] { "Core", "CoreUObject", "Engine", "ModAPI", "ModLoader" });
		PrivateDependencyModuleNames.AddRange(new[] { "HAL", "Json" });
	}
}
