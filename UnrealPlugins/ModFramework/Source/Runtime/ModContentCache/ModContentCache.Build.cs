// Copyright (c) 2026 Nelaric Contributors
using UnrealBuildTool;

/// <summary>Runtime dependencies for ModContentCache. All content production paths support cooked games.</summary>
public class ModContentCache : ModuleRules
{
	public ModContentCache(ReadOnlyTargetRules Target)
		: base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
		PublicDependencyModuleNames.AddRange(new[] { "Core", "ModContentFormat" });
		AddEngineThirdPartyPrivateStaticDependencies(Target, "OpenSSL");
		if (Target.Platform == UnrealTargetPlatform.Win64)
		{
			PublicSystemLibraries.Add("Crypt32.lib");
		}
	}
}
