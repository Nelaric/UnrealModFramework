// Copyright (c) 2026 Nelaric Contributors
// Runtime provider contracts and built-in HTTP adapters are available to games and dedicated servers.
using UnrealBuildTool;

public class ModDistribution : ModuleRules
{
	public ModDistribution(ReadOnlyTargetRules Target)
		: base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
		PublicDependencyModuleNames.AddRange(new[] { "Core", "CoreUObject", "Engine" });
		PrivateDependencyModuleNames.AddRange(new[] { "CoreOnline", "HAL", "HTTP", "Json", "JsonUtilities" });
	}
}
