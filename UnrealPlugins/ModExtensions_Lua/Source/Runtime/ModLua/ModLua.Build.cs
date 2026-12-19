// Copyright (c) 2026 Nelaric Contributors
using System.IO;
using UnrealBuildTool;

// Lua is compiled privately as C++ so protected Lua errors unwind UE values on the bridge stack.
public class ModLua : ModuleRules
{
	public ModLua(ReadOnlyTargetRules Target)
		: base(Target)
	{
		ModEnv.RegisterAuthoring(this, "Lua", "Authoring", "Mod::Editor::FLuaAuthoring");
		PrivateDependencyModuleNames.AddRange(new[] { "Core", "CoreUObject", "ModEnv", "Json" });
		PrivateIncludePaths.Add(ModuleDirectory);
		PrivateIncludePaths.Add(Path.Combine(PluginDirectory, "Source", "ThirdParty", "Lua", "src"));
		PCHUsage = PCHUsageMode.NoPCHs;
		bUseUnity = false;
		bEnableExceptions = true;
		RuntimeDependencies.Add("$(PluginDir)/Source/ThirdParty/Lua/LICENSE", StagedFileType.NonUFS);
	}
}
