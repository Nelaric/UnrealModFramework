// Copyright (c) 2026 Nelaric Contributors
using System.Collections.Generic;
using System.Text.RegularExpressions;
using EpicGames.Core;
using UnrealBuildTool;

public class ModLoader : ModuleRules
{
	public ModLoader(ReadOnlyTargetRules Target)
		: base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
		// Track the file that controls the compiled SDK version and the author SDK cook targets.
		var files = new List<ConfigFile>();
		if (Target.ProjectFile != null)
		{
			var file = FileReference.Combine(Target.ProjectFile.Directory, "Config", "DefaultGameMod.ini");
			if (FileReference.Exists(file))
			{
				ExternalDependencies.Add(file.FullName);
				files.Add(new ConfigFile(file));
			}
		}
		var gameMod = new ConfigHierarchy(files);
		ExportMetadata.ConfigureRuntime(this, Target, gameMod);

		string sdkVersion = "0.0.0";
		if (gameMod.GetString("ModSDK", "SDKVersion", out string configured))
		{
			if (!Regex.IsMatch(configured, @"\A[0-9]+\.[0-9]+\.[0-9]+\z"))
			{
				throw new BuildException(
					"DefaultGameMod.ini [ModSDK] SDKVersion must contain three numeric components."
				);
			}
			sdkVersion = configured;
		}
		PrivateDefinitions.Add("UMF_AUTHOR_SDK_VERSION=\"" + sdkVersion + "\"");
		PublicDependencyModuleNames.AddRange(new[] { "Core", "CoreUObject", "Engine" });
		PrivateDependencyModuleNames.AddRange(new[] { "AssetRegistry", "HAL", "Json", "PakFile", "RenderCore" });
		if (Target.IsInPlatformGroup(UnrealPlatformGroup.Linux))
		{
			PublicSystemLibraries.Add("dl");
		}
		if (Target.bBuildEditor)
		{
			PrivateDependencyModuleNames.Add("UnrealEd");
		}
		AddEngineThirdPartyPrivateStaticDependencies(Target, "OpenSSL");
	}
}
