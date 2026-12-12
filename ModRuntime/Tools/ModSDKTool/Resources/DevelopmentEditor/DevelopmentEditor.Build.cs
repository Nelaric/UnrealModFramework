// Copyright (c) 2026 Nelaric Contributors
using System.IO;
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
		// A standalone editor bundles the wire format privately. SDK plugins share the runtime module.
		string format = Path.Combine(ModuleDirectory, "Private", "ModContentFormat");
		if (Directory.Exists(format))
		{
			PrivateDefinitions.Add("MODCONTENTFORMAT_API=");
			PrivateIncludePaths.Add(Path.Combine(format, "Private"));
			PrivateIncludePaths.Add(Path.Combine(format, "Public"));
		}
		else
		{
			PrivateDependencyModuleNames.Add("ModContentFormat");
		}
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
