// Copyright (c) 2026 Nelaric Contributors
// The provider is private to the distribution registry. ZIP transport also runs on mobile.
using UnrealBuildTool;

public class ModDistributionNexus : ModuleRules
{
	public ModDistributionNexus(ReadOnlyTargetRules Target)
		: base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
		PrivateDependencyModuleNames.AddRange(new[] { "Core", "CoreUObject", "HTTP", "Json", "ModDistribution" });
		AddEngineThirdPartyPrivateStaticDependencies(Target, "zlib");
	}
}
