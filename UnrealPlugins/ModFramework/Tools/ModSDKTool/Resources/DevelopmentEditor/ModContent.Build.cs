// Copyright (c) 2026 Nelaric Contributors
using System.IO;
using UnrealBuildTool;

/// <summary>The author SDK compiles only the portable format shared with the host.</summary>
public class ModContent : ModuleRules
{
	public ModContent(ReadOnlyTargetRules Target)
		: base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
		PublicDependencyModuleNames.AddRange(
			new[] { "Core", "CoreUObject", "Engine", "AssetRegistry", "Json", "Projects" }
		);
		PublicIncludePaths.Add(Path.Combine(ModuleDirectory, "Public", "Format"));
		PrivateIncludePaths.Add(Path.Combine(ModuleDirectory, "Private", "Format"));
		AddEngineThirdPartyPrivateStaticDependencies(Target, "OpenSSL");
	}
}
