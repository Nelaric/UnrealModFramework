// Copyright (c) 2026 Nelaric Contributors
using UnrealBuildTool;

public class UnitTests : ModuleRules
{
	public UnitTests(ReadOnlyTargetRules Target)
		: base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
		PrivateDependencyModuleNames.Add("Core");
	}
}
