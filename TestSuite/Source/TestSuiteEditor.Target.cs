// Copyright (c) 2026 Nelaric Contributors
using UnrealBuildTool;

public class TestSuiteEditorTarget : TargetRules
{
	public TestSuiteEditorTarget(TargetInfo Target)
		: base(Target)
	{
		Type = TargetType.Editor;
		DefaultBuildSettings = BuildSettingsVersion.V5;
		IncludeOrderVersion = EngineIncludeOrderVersion.Unreal5_6;
		// CI builds private copies from scratch. Common still opts out of unity
		// for the public-header and generated ABI compilation probes.
		if (System.Environment.GetEnvironmentVariable("CI_EDITOR_CASES") != null)
		{
			bUseAdaptiveUnityBuild = false;
			MinGameModuleSourceFilesForUnityBuild = 2;
			DebugInfo = DebugInfoMode.None;
		}
		// The installed CI SDK omits the Linux Breakpad symbol dumper.
		LinuxPlatform.bDisableDumpSyms = true;
		ExtraModuleNames.Add("Infrastructure");
	}
}
