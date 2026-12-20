// Copyright (c) 2026 Nelaric Contributors
using System.Collections.Generic;
using System.IO;
using System.Text.RegularExpressions;
using EpicGames.Core;
using UnrealBuildBase;
using UnrealBuildTool;

public class ModLoader : ModuleRules
{
	public ModLoader(ReadOnlyTargetRules Target)
		: base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
		// Track the file that controls the compiled SDK version.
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
		if (
			Target.ProjectFile != null
			&& Target.Type is TargetType.Game or TargetType.Client or TargetType.Server or TargetType.Editor
		)
		{
			// The metadata pass can run after the rest of ModLoader has compiled. A normal
			// module source root keeps this unit out of UBT's generated-code unity files.
			UnityFileTypes &= ~UnityFileType.Cpp;
			PrivateIncludePaths.Add(Path.Combine(ModuleDirectory, "Private"));
			var directory = DirectoryReference.Combine(
				Target.ProjectFile.Directory,
				"Intermediate",
				"ModTools",
				"Sources",
				Target.Name,
				Target.Platform.ToString(),
				Target.Configuration.ToString(),
				Target.Architectures.ToString(),
				"ModLoader",
				"ContentBinding"
			);
			if (
				(Directory.CreateDirectory(directory.FullName).Attributes & FileAttributes.ReparsePoint) != 0
				|| !ConditionalAddModuleDirectory(directory)
			)
			{
				throw new BuildException($"ModFramework: cannot register the ModLoader binding at {directory}.");
			}
			// Reserve an action for the first build. MHT replaces its input before the
			// native link. Bootstrap and legacy projects have no portable identity.
			string unit = Path.Combine(directory.FullName, "ModLoader.Content.umfhost.cpp");
			if (!File.Exists(unit))
			{
				File.WriteAllText(unit, "#include \"ModHostContentBinding.inl\"\n");
				DirectoryItem.ResetCachedInfo(directory.FullName);
			}
		}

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
		PublicDependencyModuleNames.AddRange(new[] { "Core", "CoreUObject", "Engine", "Json", "ModContentFormat" });
		PrivateDependencyModuleNames.AddRange(
			new[]
			{
				"AssetRegistry",
				"HAL",
				"PakFile",
				"RenderCore",
				"RHI",
				"ModContentWriter",
				"ModContentBuilder",
				"ModContentCache",
				// Supplies the variant macro and the target-local generated include root.
				// ModEnv already publishes the build descriptor via ConfigureRuntime.
				"ExportMetadata",
			}
		);
		if (Target.bBuildEditor)
		{
			PrivateDependencyModuleNames.Add("UnrealEd");
		}
		AddEngineThirdPartyPrivateStaticDependencies(Target, "OpenSSL");
	}
}
