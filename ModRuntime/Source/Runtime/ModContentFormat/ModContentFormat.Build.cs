// Copyright (c) 2026 Nelaric Contributors
using UnrealBuildTool;

/// <summary>Runtime dependencies for ModContentFormat. All content production paths support cooked games.</summary>
public class ModContentFormat : ModuleRules
{
	public ModContentFormat(ReadOnlyTargetRules Target)
		: base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
		PublicDependencyModuleNames.AddRange(new[] { "Core", "CoreUObject" });
		PrivateDependencyModuleNames.AddRange(new[] { "Json" });
		AddEngineThirdPartyPrivateStaticDependencies(Target, "OpenSSL");
	}
}
