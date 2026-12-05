// Copyright (c) 2026 Nelaric Contributors
using UnrealBuildTool;

public class ModRuntimeEditor : ModuleRules
{
	public ModRuntimeEditor(ReadOnlyTargetRules Target)
		: base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
		PrivateDependencyModuleNames.AddRange(
			new[]
			{
				"AssetRegistry",
				"Core",
				"CoreUObject",
				"Engine",
				"ExportCodeGenerator",
				"Json",
				"MainFrame",
				"ModLoader",
				"OutputLog",
				"Projects",
				"Slate",
				"SlateCore",
				"ToolMenus",
				"UnrealEd",
			}
		);
	}
}
