// Copyright (c) 2026 Nelaric Contributors
using UnrealBuildTool;

public class ModBP : ModuleRules
{
	public ModBP(ReadOnlyTargetRules Target)
		: base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
		PublicDependencyModuleNames.AddRange(new[] { "Core", "CoreUObject", "ModEnv" });
		PrivateDependencyModuleNames.AddRange(new[] { "Engine", "AssetRegistry", "ModLoader" });
	}
}
