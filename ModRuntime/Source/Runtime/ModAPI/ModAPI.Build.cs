// Copyright (c) 2026 Nelaric Contributors
using UnrealBuildTool;

/// <summary>Preserves the single ModAPI dependency used by game modules.</summary>
public class ModAPI : ModuleRules
{
	public ModAPI(ReadOnlyTargetRules Target)
		: base(Target)
	{
		// An external module contributes both import libraries directly to each consumer.
		// A forwarding DLL would expose the headers but lose those links in modular builds.
		Type = ModuleType.External;
		PublicDependencyModuleNames.AddRange(new[] { "ModAPICore", "ModEnv" });
	}
}
