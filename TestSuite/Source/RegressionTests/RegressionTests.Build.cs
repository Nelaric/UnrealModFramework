// Copyright (c) 2026 Nelaric Contributors
using UnrealBuildTool;

public class RegressionTests : ModuleRules
{
	public RegressionTests(ReadOnlyTargetRules Target)
		: base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
		PrivateDependencyModuleNames.Add("Core");
	}
}
