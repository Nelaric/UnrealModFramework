// Copyright (c) 2026 Nelaric Contributors
// The REST provider uses UE HTTP, the active platform identity and zlib for ZIP transport.
using UnrealBuildTool;

public class ModDistributionModio : ModuleRules
{
	public ModDistributionModio(ReadOnlyTargetRules Target)
		: base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
		PrivateDependencyModuleNames.AddRange(
			new[] { "Core", "CoreUObject", "HTTP", "Json", "ModDistribution", "OnlineSubsystem" }
		);
		AddEngineThirdPartyPrivateStaticDependencies(Target, "zlib");
	}
}
