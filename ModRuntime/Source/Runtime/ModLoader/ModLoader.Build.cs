// Copyright (c) 2026 Nelaric Contributors
using System.IO;
using System.Text.RegularExpressions;
using EpicGames.Core;
using UnrealBuildTool;

public class ModLoader : ModuleRules
{
	public ModLoader(ReadOnlyTargetRules Target)
		: base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
		ExportMetadata.ConfigureRuntime(this, Target);
		// COMPAT: Embed the author SDK version in the Game release record.
		// Track the config so a version edit invalidates cached build rules.
		string sdkVersion = "0.0.0";
		if (Target.ProjectFile != null)
		{
			string config = Path.Combine(Target.ProjectFile.Directory.FullName, "Config", "ModSDK.json");
			if (File.Exists(config))
			{
				ExternalDependencies.Add(config);
				var settings = JsonObject.Read(new FileReference(config));
				if (settings.TryGetStringField("sdkVersion", out string configured))
				{
					if (!Regex.IsMatch(configured, @"\A[0-9]+\.[0-9]+\.[0-9]+\z"))
					{
						throw new BuildException("ModSDK.json: sdkVersion must contain three numeric components.");
					}
					sdkVersion = configured;
				}
			}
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
