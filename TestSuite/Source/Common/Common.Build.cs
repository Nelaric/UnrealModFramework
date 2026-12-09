// Copyright (c) 2026 Nelaric Contributors
using UnrealBuildTool;

public class Common : ModuleRules
{
	public Common(ReadOnlyTargetRules Target)
		: base(Target)
	{
		PCHUsage = PCHUsageMode.NoPCHs;
		bUseUnity = false;
		bEnableExceptions = true;
		PublicDependencyModuleNames.AddRange(new[] { "Core", "CoreUObject", "Engine", "ExportMetadata", "ModAPI" });
		PrivateDependencyModuleNames.Add("ModLoader");
		ExportMetadata.ConfigureExportModule(this, Target, ConditionalAddModuleDirectory);
	}
}
