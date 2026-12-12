// Copyright (c) 2026 Nelaric Contributors
using UnrealBuildTool;

/// <summary>Owns the API registry and value bindings shared by the host and its execution environment.</summary>
public class ModAPICore : ModuleRules
{
	public ModAPICore(ReadOnlyTargetRules Target)
		: base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
		PublicDependencyModuleNames.AddRange(new[] { "Core", "CoreUObject", "Engine", "ExportMetadata" });
		PrivateDependencyModuleNames.Add("ModLoader");
	}
}
