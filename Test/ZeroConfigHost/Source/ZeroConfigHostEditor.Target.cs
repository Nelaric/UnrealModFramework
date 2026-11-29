// Copyright (c) 2026 Nelaric Contributors
using UnrealBuildTool;

public class ZeroConfigHostEditorTarget : TargetRules
{
	public ZeroConfigHostEditorTarget(TargetInfo Target)
		: base(Target)
	{
		Type = TargetType.Editor;
		DefaultBuildSettings = BuildSettingsVersion.Latest;
		IncludeOrderVersion = EngineIncludeOrderVersion.Latest;
		ExtraModuleNames.Add("ZeroConfigHost");
	}
}
