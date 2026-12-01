// Copyright (c) 2026 Nelaric Contributors
using UnrealBuildTool;

public class IntegrationTests : ModuleRules
{
	public IntegrationTests(ReadOnlyTargetRules Target)
		: base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
		PrivateDependencyModuleNames.Add("Core");
	}
}
