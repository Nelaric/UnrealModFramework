// Copyright (c) 2026 Nelaric Contributors
using UnrealBuildTool;

public class ModFrameworkEditor : ModuleRules
{
	public ModFrameworkEditor(ReadOnlyTargetRules Target)
		: base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
		PublicDependencyModuleNames.AddRange(new[] { "Core", "CoreUObject" });
		PrivateDependencyModuleNames.AddRange(
			new[]
			{
				"AssetRegistry",
				"Engine",
				"ExportCodeGenerator",
				"ExportMetadata",
				"Json",
				"MainFrame",
				"ModLoader",
				"OutputLog",
				"Projects",
				"PropertyEditor",
				"Settings",
				"Slate",
				"SlateCore",
				"ToolMenus",
				"UnrealEd",
			}
		);
	}
}
