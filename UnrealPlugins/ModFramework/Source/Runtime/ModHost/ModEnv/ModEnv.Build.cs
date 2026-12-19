// Copyright (c) 2026 Nelaric Contributors
using System;
using System.IO;
using System.Text;
using System.Text.RegularExpressions;
using UnrealBuildTool;

public class ModEnv : ModuleRules
{
	/// <summary>
	/// Export an author-only adapter from an enabled executor module. Its dedicated directory contains
	/// Adapter.h, private helper headers and optionally Resources/. The adapter implements IModAuthoring.
	/// Include GenerateSDK.h for adapters that produce resources at SDK export, before the first Mod build.
	/// UBT supplies the owning module path; a Mod package cannot register a tool or choose an executable.
	/// </summary>
	public static void RegisterAuthoring(ModuleRules module, string executorId, string directory, string adapterType)
	{
		if (
			!Regex.IsMatch(executorId, @"\A[A-Za-z][A-Za-z0-9_.-]{0,94}\z")
			|| !Regex.IsMatch(adapterType, @"\A[A-Za-z_]\w*(::[A-Za-z_]\w*)*\z")
			|| Path.IsPathRooted(directory)
			|| directory.Contains('|')
		)
		{
			throw new BuildException("Invalid ModEnv authoring adapter registration.");
		}
		string header = Path.GetFullPath(Path.Combine(module.ModuleDirectory, directory, "Adapter.h"));
		if (!File.Exists(header))
		{
			throw new BuildException($"Missing ModEnv authoring adapter: {header}");
		}
		module.ExternalDependencies.Add(header);
		// The value is a valid C++ token even when a plugin uses a non-ASCII directory.
		string marker = Convert.ToHexString(Encoding.UTF8.GetBytes($"{executorId}|{directory}|{adapterType}"));
		module.PublicDefinitions.Add($"UMF_AUTHORING_{marker}=1");
	}

	public ModEnv(ReadOnlyTargetRules Target)
		: base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
		ExportMetadata.ConfigureRuntime(this, Target);
		PublicDependencyModuleNames.AddRange(new[] { "Core", "CoreUObject", "Engine", "ModAPI", "ModLoader" });
		PrivateDependencyModuleNames.AddRange(new[] { "HAL", "Json" });
	}
}
