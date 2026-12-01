// Copyright (c) 2026 Nelaric Contributors
using UnrealBuildTool;

public class ReliabilityTests : ModuleRules
{
	public ReliabilityTests(ReadOnlyTargetRules Target)
		: base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
		PrivateDependencyModuleNames.Add("Core");
	}
}
