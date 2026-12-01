// Copyright (c) 2026 Nelaric Contributors
using UnrealBuildTool;

public class Infrastructure : ModuleRules
{
	public Infrastructure(ReadOnlyTargetRules Target)
		: base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
		PrivateDependencyModuleNames.Add("Core");
		if (Target.Type == TargetType.Editor)
		{
			PublicDependencyModuleNames.AddRange(new[] { "CoreUObject", "Engine", "ModAPI" });
			PrivateDependencyModuleNames.Add("Common");
		}
	}
}
