// Copyright (c) 2026 Nelaric Contributors
using System.IO;
using EpicGames.Core;
using UnrealBuildBase;
using UnrealBuildTool;

/// <summary>Preserves the single ModAPI dependency used by game modules.</summary>
public class ModAPI : ModuleRules
{
	public ModAPI(ReadOnlyTargetRules Target)
		: base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
		PublicDependencyModuleNames.AddRange(new[] { "Core", "CoreUObject", "Engine", "ModAPICore", "ModEnv" });

		// UBT stops propagating module libraries at a DLL boundary. Keep
		// imports for the two owners of the public API on each consumer.
		if (
			Target.LinkType == TargetLinkType.Modular
			&& !Target.bMergeModules
			&& (
				Target.Platform == UnrealTargetPlatform.Win64
				|| Target.Platform == UnrealTargetPlatform.Linux
				|| Target.Platform == UnrealTargetPlatform.Mac
			)
		)
		{
			AddServiceLibraries(Target);
		}
	}

	/// <summary>Names the installed build's link products before they exist.</summary>
	/// <param name="target">Target building both service modules.</param>
	private void AddServiceLibraries(ReadOnlyTargetRules target)
	{
		var plugin = new DirectoryReference(PluginDirectory);
		bool shared = target.BuildEnvironment == TargetBuildEnvironment.Shared;
		bool external =
			target.ProjectFile is { } project
			&& ProjectDescriptor
				.FromFile(project)
				.AdditionalPluginDirectories.Exists(dir => plugin.IsUnderDirectory(dir));
		string root =
			(external || !shared) && target.ProjectFile != null
				? target.ProjectFile.Directory.FullName
				: PluginDirectory;
		string app = shared && target.Type != TargetType.Program ? "Unreal" + target.Type : target.Name;
		var config = target.Configuration;
		if (config == UnrealTargetConfiguration.DebugGame && plugin.IsUnderDirectory(Unreal.EngineDirectory))
		{
			config = UnrealTargetConfiguration.Development;
		}

		var platform = target.Platform;
		var architectures = UnrealArchitectureConfig.ForPlatform(platform);
		string separator = target.DecoratedSeparator;
		foreach (string module in new[] { "ModAPICore", "ModEnv" })
		{
			string binary = app + separator + module;
			if (config != target.UndecoratedConfiguration)
			{
				binary += separator + platform + separator + config;
			}
			if (architectures.RequiresArchitectureFilenames(target.Architectures))
			{
				binary += target.Architectures.ToString();
			}

			// PublicPreBuildLibraries keeps a file dependency for clean builds.
			if (platform == UnrealTargetPlatform.Win64)
			{
				PublicPreBuildLibraries.Add(
					Path.Combine(
						root,
						"Intermediate",
						external ? "External" : string.Empty,
						"Build",
						platform.ToString(),
						architectures.GetFolderNameForArchitectures(target.Architectures),
						app,
						config.ToString(),
						module,
						binary + ".lib"
					)
				);
			}
			else
			{
				string library = platform == UnrealTargetPlatform.Linux ? "lib" + binary + ".so" : binary + ".dylib";
				PublicPreBuildLibraries.Add(Path.Combine(root, "Binaries", platform.ToString(), library));
			}
		}
	}
}
