// Copyright (c) 2026 Nelaric Contributors
using UnrealBuildTool;

public class ModBP : ModuleRules
{
	public ModBP(ReadOnlyTargetRules Target)
		: base(Target)
	{
		ModEnv.RegisterAuthoring(this, "Blueprint", "Authoring", "Mod::Editor::FBlueprintAuthoring");
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
		PrivateDependencyModuleNames.AddRange(new[] { "Core", "CoreUObject", "Engine", "AssetRegistry", "ModEnv" });
	}
}
