// Copyright (c) 2026 Nelaric Contributors
using UnrealBuildTool;

// Desktop client integration. Only this optional provider links the engine's Steamworks SDK.
public class ModDistributionSteam : ModuleRules
{
	public ModDistributionSteam(ReadOnlyTargetRules Target)
		: base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
		PrivateDependencyModuleNames.AddRange(
			new[] { "Core", "CoreUObject", "Json", "ModDistribution", "SteamShared", "Steamworks" }
		);
	}
}
