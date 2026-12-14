// Copyright (c) 2026 Nelaric Contributors
// The REST provider uses UE HTTP, the active platform identity and zlib for ZIP transport.
using System.Linq;
using UnrealBuildTool;

public class ModDistributionModio : ModuleRules
{
	public ModDistributionModio(ReadOnlyTargetRules Target)
		: base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
		PrivateDependencyModuleNames.AddRange(new[] { "Core", "CoreUObject", "HTTP", "Json", "ModDistribution" });

		// REST and game-supplied sessions also work in engine distributions without OSS.
		bool hasIdentity =
			Plugins.GetPlugin("OnlineSubsystem") != null && !Target.DisablePlugins.Contains("OnlineSubsystem");
		PrivateDefinitions.Add("UMF_MODIO_WITH_OSS=" + (hasIdentity ? "1" : "0"));
		if (hasIdentity)
		{
			PrivateDependencyModuleNames.Add("OnlineSubsystem");
		}
		AddEngineThirdPartyPrivateStaticDependencies(Target, "zlib");
	}
}
