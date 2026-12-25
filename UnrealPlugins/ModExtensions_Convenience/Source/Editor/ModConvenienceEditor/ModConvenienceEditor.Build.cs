// Copyright (c) 2026 Nelaric Contributors
using UnrealBuildTool;

/// <summary>Compiles the unified Blueprint content slot node.</summary>
public class ModConvenienceEditor : ModuleRules
{
	public ModConvenienceEditor(ReadOnlyTargetRules Target)
		: base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
		PublicDependencyModuleNames.AddRange(new[] { "Core", "CoreUObject", "Engine", "BlueprintGraph" });
		PrivateDependencyModuleNames.AddRange(
			new[] { "GraphEditor", "KismetCompiler", "ModConvenience", "Slate", "SlateCore", "UnrealEd" }
		);
	}
}
