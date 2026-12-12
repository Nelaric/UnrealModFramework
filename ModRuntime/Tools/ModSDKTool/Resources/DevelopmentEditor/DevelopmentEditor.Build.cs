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
				"AudioExtensions",
				"AudioPlatformConfiguration",
				"Core",
				"CoreUObject",
				"Engine",
				"ImageCore",
				"Json",
				"ModContentFormat",
				"NavigationSystem",
				"PhysicsCore",
				"Projects",
				"RenderCore",
				"RHI",
				"Slate",
				"SlateCore",
				"TargetPlatform",
				"TextureCompressor",
				"ToolMenus",
				"UnrealEd",
			}
		);
	}
}
