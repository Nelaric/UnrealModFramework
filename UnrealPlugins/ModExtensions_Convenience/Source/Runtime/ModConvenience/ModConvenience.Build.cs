// Copyright (c) 2026 Nelaric Contributors
using UnrealBuildTool;

public class ModConvenience : ModuleRules
{
	public ModConvenience(ReadOnlyTargetRules Target)
		: base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
		PublicDependencyModuleNames.AddRange(
			new[] { "Core", "CoreUObject", "Engine", "ModAPI", "ModEnv", "Niagara", "UMG" }
		);
		PrivateDependencyModuleNames.AddRange(new[] { "ModLoader", "NetCore", "CoreOnline", "SlateCore" });
	}
}
