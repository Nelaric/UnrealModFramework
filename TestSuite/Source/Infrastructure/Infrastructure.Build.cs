// Copyright (c) 2026 Nelaric Contributors
using UnrealBuildTool;

public class Infrastructure : ModuleRules
{
	public Infrastructure(ReadOnlyTargetRules Target)
		: base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
		PrivateDependencyModuleNames.Add("Core");
		PublicDependencyModuleNames.AddRange(new[] { "CoreUObject", "Engine", "ModAPI" });
		if (Target.Type == TargetType.Editor)
		{
			PrivateDependencyModuleNames.Add("Common");
		}
	}
}
