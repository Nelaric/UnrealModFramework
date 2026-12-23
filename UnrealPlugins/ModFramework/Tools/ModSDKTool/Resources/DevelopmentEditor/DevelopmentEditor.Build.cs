// Copyright (c) 2026 Nelaric Contributors
using UnrealBuildTool;

public class DevelopmentEditor : ModuleRules
{
	public DevelopmentEditor(ReadOnlyTargetRules Target)
		: base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
		CppStandard = CppStandardVersion.Cpp20;
		bEnableExceptions = true;
		AddEngineThirdPartyPrivateStaticDependencies(Target, "OpenSSL");
		PrivateDependencyModuleNames.AddRange(
			new[]
			{
				"AssetRegistry",
				"AssetTools",
				"BlueprintGraph",
				"ContentBrowser",
				"ApplicationCore",
				"DirectoryWatcher",
				"Kismet",
				"KismetCompiler",
				"PropertyEditor",
				"Core",
				"CoreUObject",
				"DesktopPlatform",
				"Engine",
				"InputCore",
				"Json",
				"Projects",
				"Slate",
				"SlateCore",
				"TargetPlatform",
				"ToolMenus",
				"ToolWidgets",
				"UnrealEd",
			}
		);
	}
}
