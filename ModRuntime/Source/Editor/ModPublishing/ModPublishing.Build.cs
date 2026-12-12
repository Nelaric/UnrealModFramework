// Copyright (c) 2026 Nelaric Contributors
// Editor publishing and standalone author-project SDK distribution.
using UnrealBuildTool;

public class ModPublishing : ModuleRules
{
	public ModPublishing(ReadOnlyTargetRules Target)
		: base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
		PublicDependencyModuleNames.AddRange(new[] { "Core", "CoreUObject", "Engine", "ModDistribution" });
		PrivateDependencyModuleNames.AddRange(new[] { "Json", "JsonUtilities", "ModContentFormat", "ModLoader" });
	}
}
