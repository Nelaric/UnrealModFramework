// Copyright (c) 2026 Nelaric Contributors
using System.IO;
using System.Linq;
using UnrealBuildTool;

// Desktop client integration. Only this optional provider links the engine's Steamworks SDK.
public class ModDistributionSteam : ModuleRules
{
	public ModDistributionSteam(ReadOnlyTargetRules Target)
		: base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
		PrivateDependencyModuleNames.Add("Core");
		string sdk = Path.Combine(Target.UEThirdPartySourceDirectory, "Steamworks");
		bool hasSteam =
			Plugins.GetPlugin("SteamShared") != null
			&& !Target.DisablePlugins.Contains("SteamShared")
			&& Directory.Exists(sdk)
			&& Directory
				.EnumerateDirectories(sdk, "Steam*")
				.Any(version => File.Exists(Path.Combine(version, "sdk", "public", "steam", "steam_api.h")));
		PrivateDefinitions.Add("UMF_WITH_STEAM_WORKSHOP=" + (hasSteam ? "1" : "0"));
		if (hasSteam)
		{
			PrivateDependencyModuleNames.AddRange(
				new[] { "CoreUObject", "Json", "ModDistribution", "SteamShared", "Steamworks" }
			);
		}
	}
}
