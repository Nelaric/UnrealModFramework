// Copyright (c) 2026 Nelaric Contributors
using UnrealBuildTool;

public class ZeroConfigHostTarget : TargetRules
{
	public ZeroConfigHostTarget(TargetInfo Target)
		: base(Target)
	{
		Type = TargetType.Game;
		DefaultBuildSettings = BuildSettingsVersion.Latest;
		IncludeOrderVersion = EngineIncludeOrderVersion.Latest;
		ExtraModuleNames.Add("ZeroConfigHost");
	}
}
