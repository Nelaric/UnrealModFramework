// Copyright (c) 2026 Nelaric Contributors
using System.IO;
using System.Linq;
using EpicGames.Core;
using UnrealBuildTool;

public class ModConvenience : ModuleRules
{
	public ModConvenience(ReadOnlyTargetRules Target)
		: base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
		PublicDependencyModuleNames.AddRange(new[] { "Core", "CoreUObject", "Engine", "ModAPI", "ModEnv", "UMG" });
		PrivateDependencyModuleNames.AddRange(new[] { "ModLoader", "NetCore", "CoreOnline", "SlateCore" });
		// Keep Niagara types out of the UHT manifest on reduced engine installs.
		bool withNiagara =
			File.Exists(Path.Combine(EngineDirectory, "Plugins", "FX", "Niagara", "Niagara.uplugin"))
			&& !Target.DisablePlugins.Contains("Niagara")
			&& (
				Target.ProjectFile == null
				|| ProjectDescriptor.FromFile(Target.ProjectFile).Plugins?.Any(p => p.Name == "Niagara" && !p.bEnabled)
					!= true
			);
		PublicDefinitions.Add("MODCONVENIENCE_WITH_NIAGARA=" + (withNiagara ? "1" : "0"));
		if (withNiagara)
		{
			PublicDependencyModuleNames.Add("Niagara");
			var sources = DirectoryReference.Combine(
				new DirectoryReference(PluginDirectory),
				"Source",
				"Runtime",
				"ModConvenienceNiagara"
			);
			if (!ConditionalAddModuleDirectory(sources))
			{
				throw new BuildException("Missing ModConvenience Niagara adapter sources.");
			}
		}
	}
}
