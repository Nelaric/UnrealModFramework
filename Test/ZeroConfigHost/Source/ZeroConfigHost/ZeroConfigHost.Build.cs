// Copyright (c) 2026 Nelaric Contributors
using UnrealBuildTool;

public class ZeroConfigHost : ModuleRules
{
	public ZeroConfigHost(ReadOnlyTargetRules Target)
		: base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
		PublicDependencyModuleNames.AddRange(new[] { "Core", "CoreUObject", "Engine" });
	}
}
