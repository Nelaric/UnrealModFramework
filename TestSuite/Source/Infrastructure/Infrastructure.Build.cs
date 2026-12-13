// Copyright (c) 2026 Nelaric Contributors
using UnrealBuildTool;

public class Infrastructure : ModuleRules
{
	public Infrastructure(ReadOnlyTargetRules Target)
		: base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
		PrivateDependencyModuleNames.Add("Core");
		PublicDependencyModuleNames.AddRange(new[] { "CoreUObject", "Engine", "ModAPI", "ModEnv" });
		if (Target.Type == TargetType.Editor)
		{
			PrivateDependencyModuleNames.AddRange(new[] { "Common", "ModLoader", "ExportMetadata" });
			PrivateIncludePaths.Add(
				System.IO.Path.Combine(
					ModuleDirectory,
					"../../Plugins/ModRuntime/Source/Runtime/ModHost/ModEnv/Private"
				)
			);
		}
	}
}
