// Copyright (c) 2026 Nelaric Contributors
using System;
using System.Collections.Generic;
using System.IO;
using System.IO.Enumeration;
using System.Linq;
using System.Reflection;
using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using System.Threading;
using EpicGames.Core;
using UnrealBuildBase;
using UnrealBuildTool;

public class ExportMetadata : ModuleRules
{
	public ExportMetadata(ReadOnlyTargetRules Target)
		: base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
		PublicDependencyModuleNames.Add("Core");
		if (IsHostTarget(Target))
		{
			string generated = VariantDirectory(
				Path.Combine(
					Target.ProjectFile!.Directory.FullName,
					"Intermediate",
					"ModTools",
					"ModHeaderTool",
					"Generated"
				),
				Target
			);
			string sdk = Path.Combine(generated, "SDK", "Public");
			Directory.CreateDirectory(sdk);
			PublicIncludePaths.Add(sdk);
			PublicIncludePaths.Add(generated);
			AddHostDefinitions(this, Target);
		}
	}

	/** @brief <summary>Sets export definitions and registers native host
	 * generation steps for UBT.</summary> <param name="target">The host target
	 * rules to update.</param> <param name="buildNativeTools">Whether a
	 * pre-build step may build missing native tools.</param> <exception
	 * cref="BuildException">Required host target inputs or bootstrap
	 * prerequisites are invalid.</exception>
	 */
	public static void ConfigureTarget(TargetRules target, bool buildNativeTools = true)
	{
		bool bootstrap = IsBootstrap();
		if (
			bootstrap
			&& (target.Type != TargetType.Editor || target.Configuration != UnrealTargetConfiguration.Development)
		)
		{
			throw new BuildException("-MHTBootstrap requires a Development Editor target.");
		}
		bool deferBindings =
			bootstrap || IsNativeAnalysis() || IsEditorRefresh() || HasArgument("-UmfDeferLinkedBindings");
		target.ProjectDefinitions.Add("MOD_API_BOOTSTRAP=" + (deferBindings ? "1" : "0"));
		if (
			bootstrap
			|| IsNativeAnalysis()
			|| UsesNativeBuildPipeline()
			|| IsEditorRefresh()
			|| ContractRoot() != null
			|| HasArgument("-Mode=GenerateClangDatabase")
			|| HasArgument("-Mode=JsonExport")
		)
		{
			return;
		}
		var project = target.ProjectFile ?? throw new BuildException("ModRuntime tools require a project target.");
		string root = project.Directory.FullName;
		var rules =
			RulesCompiler.GetFileNameFromType(typeof(ExportMetadata))
			?? throw new BuildException("Could not locate the ModRuntime module rules.");
		string tools = Path.GetFullPath(Path.Combine(Path.GetDirectoryName(rules)!, "..", "..", "..", "Tools"));
		string buildScript = Path.Combine(tools, OperatingSystem.IsWindows() ? "Build.bat" : "Build.sh");
		if (
			buildNativeTools
			&& Environment.GetEnvironmentVariable("UMF_NATIVE_TOOLS_READY") != "1"
			&& File.Exists(buildScript)
		)
		{
			// COMPAT: cmd.exe CALL expands percent escapes a second time.
			string command = OperatingSystem.IsWindows()
				? $"call {QuoteCommandPath(buildScript.Replace("%", "%%"))} --target ModTool || exit /b 1"
				: $"sh {QuotePosixPath(buildScript)} --target ModTool || exit $?";
			target.PreBuildSteps.Add(command);
		}
		string configured = Environment.GetEnvironmentVariable("UMF_MOD_TOOL_EXECUTABLE");
		string suffix = OperatingSystem.IsWindows() ? ".exe" : "";
		string executable = Path.Combine(tools, "build", "ModTool", "ModTool" + suffix);
		string modTool = Path.GetFullPath(configured ?? executable, root);
		string contexts = Path.Combine(
			VariantDirectory(
				Path.Combine(root, "Intermediate", "ModTools", "ModHeaderTool", "HostTargets"),
				target.Name,
				target.Platform,
				target.Configuration,
				target.Architectures
			),
			"watch.json"
		);
		string Quote(string path) => OperatingSystem.IsWindows() ? QuoteCommandPath(path) : QuotePosixPath(path);
		string buildCommand = Quote(modTool) + " build";
		target.PreBuildSteps.Add($"{buildCommand} refresh-generation-watches --contexts {Quote(contexts)}");
		string receipt = TargetReceipt
			.GetDefaultPath(project.Directory, target.Name, target.Platform, target.Configuration, target.Architectures)
			.FullName;
		bool desktop = target.Platform.ToString() is "Win64" or "Linux" or "Mac";
		// Only the Mac performing an iOS link has its device image.
		bool mobile =
			target.Type is TargetType.Game or TargetType.Client
			&& target.LinkType == TargetLinkType.Monolithic
			&& !IsMBTBuild()
			&& (
				target.Platform == UnrealTargetPlatform.Android
				|| (target.Platform == UnrealTargetPlatform.IOS && OperatingSystem.IsMacOS())
			);
		if (desktop || mobile)
		{
			target.PostBuildSteps.Add(
				$"{buildCommand} finalize-target --contexts {Quote(contexts)} --target-receipt {Quote(receipt)}"
			);
		}
		if (target.Platform.IsInGroup(UnrealPlatformGroup.Apple) && OperatingSystem.IsMacOS())
		{
			string generated = VariantDirectory(
				Path.Combine(root, "Intermediate", "ModTools", "ModHeaderTool", "Generated"),
				target.Name,
				target.Platform,
				target.Configuration,
				target.Architectures
			);
			string verify = Path.Combine(tools, "verify_macho_hooks.py");
			target.PostBuildSteps.Add(
				$"python3 {Quote(verify)} --project-dir {Quote(root)} --target-receipt {Quote(receipt)} --generated {Quote(generated)}"
			);
		}
	}

	/// <summary>Link generated hooks to both the API registry and the host environment.</summary>
	/// <param name="owner">The module that owns the host exports.</param>
	private static void ConfigureHost(ModuleRules owner)
	{
		if (
			!owner.PublicDependencyModuleNames.Contains("ModAPI")
			&& !owner.PrivateDependencyModuleNames.Contains("ModAPI")
		)
		{
			owner.PrivateDependencyModuleNames.Add("ModAPI");
		}
	}

	/** @brief <summary>Registers C++ exports and redirects stock UBT host builds
	 * to source copies.</summary> <param name="owner">The module that owns the
	 * C++ export declarations.</param> <param name="target">The target
	 * selecting the source-copy variant.</param> <param
	 * name="addModuleDirectory">Registers a generated source root with
	 * UBT.</param> <exception cref="BuildException">UBT cannot locate or
	 * register the module's source roots.</exception>
	 */
	public static void ConfigureExportModule(
		ModuleRules owner,
		ReadOnlyTargetRules target,
		Func<DirectoryReference, bool> addModuleDirectory
	)
	{
		ConfigureHost(owner);
		if (!owner.PublicDependencyModuleNames.Contains("ExportMetadata"))
		{
			owner.PrivateDependencyModuleNames.Remove("ExportMetadata");
			owner.PublicDependencyModuleNames.Add("ExportMetadata");
		}
		// Generated translation units are outside the module. Template games can keep headers beside their rules.
		if (!owner.PrivateIncludePaths.Contains(owner.ModuleDirectory))
		{
			owner.PrivateIncludePaths.Add(owner.ModuleDirectory);
		}
		owner.bUseUnity = false;
		// The target graph reports this definition on the module that called ConfigureExportModule.
		owner.PublicDefinitions.Add("UMF_CPP_EXPORT_MODULE=1");
		if (!IsHostTarget(target))
		{
			return;
		}

		// UBT only adds its generated C++ directory for modules with reflected headers. Reserve a
		// variant-local source root so a plain C++ module can compile the same bindings directly.
		DirectoryReference projectDirectory = target.ProjectFile!.Directory;
		string variant = VariantDirectory(
			Path.Combine(projectDirectory.FullName, "Intermediate", "ModTools", "Sources"),
			target
		);
		string module = Path.Combine(variant, owner.Name);
		var bindings = new DirectoryReference(Path.Combine(module, "Bindings"));
		if ((Directory.CreateDirectory(bindings.FullName).Attributes & FileAttributes.ReparsePoint) != 0)
		{
			throw new BuildException($"ModRuntime: binding directory {bindings.FullName} is a link.");
		}
		if (!UsesSourceCopies(target))
		{
			if (!addModuleDirectory(bindings))
			{
				throw new BuildException($"ModRuntime: could not register host bindings for {owner.Name}.");
			}
			return;
		}

		// UBT adds explicit directories to its default scan roots. Redirect the defaults on this rules instance
		// so even a translation unit beside the .Build.cs is compiled from the same tree as its headers.
		const BindingFlags fields = BindingFlags.Instance | BindingFlags.NonPublic;
		var type = typeof(ModuleRules);
		var additionalDirectories =
			type.GetProperty("AdditionalModuleDirectories", fields)?.GetValue(owner)
			?? type.GetField("AdditionalModuleDirectories", fields)?.GetValue(owner);
		if (
			type.GetField("DirectoriesForModuleSubClasses", fields)?.GetValue(owner)
				is not Dictionary<Type, DirectoryReference> defaults
			|| additionalDirectories is not List<DirectoryReference> additional
			|| defaults.Count == 0
		)
		{
			throw new BuildException(
				$"ModRuntime: {owner.Name} cannot register source copies with this UBT's module rules."
			);
		}
		Type rulesType = defaults.Keys.FirstOrDefault(type => type.Name == owner.Name) ?? owner.GetType();
		string rules =
			RulesCompiler.GetFileNameFromType(rulesType)
			?? throw new BuildException($"ModRuntime: could not locate the build rules for {owner.Name}.");
		var copies = defaults
			.Values.Concat(additional)
			.Distinct()
			.Select(
				(source, index) =>
					(
						Source: source,
						Copy: new DirectoryReference(
							Path.Combine(module, index.ToString(System.Globalization.CultureInfo.InvariantCulture))
						)
					)
			)
			.ToArray();
		string document = JsonSerializer.Serialize(
			new
			{
				rules,
				rulesHash = Convert.ToHexString(SHA256.HashData(File.ReadAllBytes(rules))).ToLowerInvariant(),
				roots = copies.Select(copy => new { source = copy.Source.FullName, copy = copy.Copy.FullName }),
			}
		);
		string path = Path.Combine(module, "Sources.json");
		bool layoutChanged = !File.Exists(path) || File.ReadAllText(path) != document;
		foreach (var copy in copies)
		{
			if (layoutChanged || !Directory.Exists(copy.Copy.FullName))
			{
				// If UBT invalidated a cached makefile, its pre-build step has already run.
				InitializeSourceCopy(copy.Source.FullName, copy.Copy.FullName, module);
			}
			// UBT discovers default includes before it stages new files and ignores empty directories.
			// Register each source root with the original visibility even on its first incremental build.
			if (owner.bAddDefaultIncludePaths)
			{
				void RegisterIncludeRoot(string folder, List<string> paths)
				{
					string source = Path.Combine(copy.Source.FullName, folder);
					if (!Directory.Exists(source))
					{
						return;
					}
					string staged = Path.Combine(copy.Copy.FullName, folder);
					Directory.CreateDirectory(staged);
					if (!paths.Contains(staged))
					{
						paths.Add(staged);
					}
				}

				RegisterIncludeRoot("Public", owner.PublicIncludePaths);
				RegisterIncludeRoot("Classes", owner.PublicIncludePaths);
				RegisterIncludeRoot("Internal", owner.InternalIncludePaths);
				RegisterIncludeRoot("Private", owner.PrivateIncludePaths);
			}
		}
		foreach (Type key in defaults.Keys.ToArray())
		{
			defaults[key] = bindings;
		}
		additional.Clear();
		foreach (var copy in copies)
		{
			if (!addModuleDirectory(copy.Copy))
			{
				throw new BuildException(
					$"ModRuntime: could not register source directory {copy.Copy.FullName} for {owner.Name}."
				);
			}
		}
		string Map(string path)
		{
			string full = Path.GetFullPath(path);
			foreach (var copy in copies.OrderByDescending(entry => entry.Source.FullName.Length))
			{
				string relative = Path.GetRelativePath(copy.Source.FullName, full);
				if (
					!Path.IsPathRooted(relative)
					&& relative != ".."
					&& !relative.StartsWith(".." + Path.DirectorySeparatorChar, StringComparison.Ordinal)
				)
				{
					return Path.GetFullPath(relative, copy.Copy.FullName);
				}
			}
			return path;
		}

		// UBT resolves relative include paths after the rules constructor returns.
		var rulesFile = new FileReference(rules);
		var projectSource = DirectoryReference.Combine(projectDirectory, "Source");
		bool inProjectSource = rulesFile.IsUnderDirectory(projectSource);
		DirectoryReference includeBase = inProjectSource ? projectSource : Unreal.EngineSourceDirectory;
		DirectoryReference privateIncludeBase = includeBase;
		if (!inProjectSource && owner.Type == ModuleType.CPlusPlus && owner.bAddDefaultIncludePaths)
		{
			if (owner.IsPlugin)
			{
				privateIncludeBase = DirectoryReference.Combine(
					new DirectoryReference(owner.PluginDirectory),
					"Source"
				);
			}
			else if (rulesFile.IsUnderDirectory(projectDirectory))
			{
				privateIncludeBase = projectSource;
			}
		}

		void MapIncludePaths(List<string> paths, DirectoryReference relativeBase)
		{
			for (int index = 0; index < paths.Count; index++)
			{
				string expanded = paths[index]
					.Replace("$(ModuleDir)", owner.ModuleDirectory, StringComparison.OrdinalIgnoreCase);
				if (Path.IsPathFullyQualified(expanded))
				{
					paths[index] = Map(expanded);
					continue;
				}
				if (Path.IsPathRooted(expanded) || expanded.StartsWith("$(", StringComparison.Ordinal))
				{
					continue;
				}
				string original = Path.GetFullPath(expanded, relativeBase.FullName);
				string mapped = Map(original);
				if (mapped != original)
				{
					paths[index] = mapped;
				}
			}
		}
		MapIncludePaths(owner.PublicIncludePaths, includeBase);
		MapIncludePaths(owner.InternalIncludePaths, includeBase);
		MapIncludePaths(owner.PrivateIncludePaths, privateIncludeBase);

		if (owner.PrivatePCHHeaderFile is string privatePch)
		{
			owner.PrivatePCHHeaderFile = Path.GetRelativePath(
				owner.ModuleDirectory,
				Map(Path.GetFullPath(privatePch, owner.ModuleDirectory))
			);
		}
		if (owner.SharedPCHHeaderFile is string sharedPch)
		{
			owner.SharedPCHHeaderFile = Path.GetRelativePath(
				owner.ModuleDirectory,
				Map(Path.GetFullPath(sharedPch, owner.ModuleDirectory))
			);
		}
		if (layoutChanged)
		{
			WriteSourceCopy(path, Encoding.UTF8.GetBytes(document));
		}
		owner.ExternalDependencies.Add(path);
	}

	private static void InitializeSourceCopy(string source, string copy, string module)
	{
		string relativeCopy = Path.GetRelativePath(source, copy);
		if (
			!Path.IsPathRooted(relativeCopy)
			&& relativeCopy != ".."
			&& !relativeCopy.StartsWith(".." + Path.DirectorySeparatorChar, StringComparison.Ordinal)
		)
		{
			throw new BuildException($"ModRuntime: cannot stage source directory {source} inside itself.");
		}
		var comparer = OperatingSystem.IsWindows() ? StringComparer.OrdinalIgnoreCase : StringComparer.Ordinal;
		var directories = new HashSet<string>(comparer);
		void EnsureDirectory(string directory)
		{
			if (directories.Add(directory))
			{
				if (!comparer.Equals(directory, module))
				{
					EnsureDirectory(Path.GetDirectoryName(directory)!);
				}
				if ((Directory.CreateDirectory(directory).Attributes & FileAttributes.ReparsePoint) != 0)
				{
					throw new BuildException($"ModRuntime: source copy directory {directory} is a link.");
				}
			}
		}
		EnsureDirectory(copy);
		var files = new HashSet<string>(comparer);
		foreach (string file in SourceFiles(source))
		{
			if (file.EndsWith(".Build.cs", StringComparison.Ordinal) || !File.Exists(file))
			{
				continue;
			}
			string destination = Path.Combine(copy, Path.GetRelativePath(source, file));
			files.Add(destination);
			EnsureDirectory(Path.GetDirectoryName(destination)!);
			WriteSourceCopy(destination, File.ReadAllBytes(file));
		}
		foreach (string previous in SourceFiles(copy))
		{
			if (!files.Contains(previous))
			{
				File.Delete(previous);
			}
		}
		DirectoryItem.ResetCachedInfo(copy);
	}

	private static IEnumerable<string> SourceFiles(string root) =>
		new FileSystemEnumerable<string>(
			root,
			static (ref FileSystemEntry entry) => entry.ToFullPath(),
			new EnumerationOptions
			{
				RecurseSubdirectories = true,
				AttributesToSkip = 0,
				IgnoreInaccessible = false,
			}
		)
		{
			ShouldIncludePredicate = static (ref FileSystemEntry entry) => !entry.IsDirectory,
			ShouldRecursePredicate = static (ref FileSystemEntry entry) =>
				(entry.Attributes & FileAttributes.ReparsePoint) == 0,
		};

	private static void WriteSourceCopy(string path, byte[] bytes)
	{
		if (File.Exists(path) && File.ReadAllBytes(path).AsSpan().SequenceEqual(bytes))
		{
			return;
		}
		string directory = Path.GetDirectoryName(path)!;
		Directory.CreateDirectory(directory);
		string temporary = Path.Combine(directory, ".umf-copy-" + Guid.NewGuid().ToString("N"));
		try
		{
			File.WriteAllBytes(temporary, bytes);
			File.Move(temporary, path, overwrite: true);
		}
		finally
		{
			File.Delete(temporary);
		}
	}

	private static bool IsHostTarget(ReadOnlyTargetRules target) =>
		target.ProjectFile != null
		&& target.Type is TargetType.Editor or TargetType.Game or TargetType.Client or TargetType.Server;

	/// <summary>Checks the game and Editor CPU pairs shared by UBT modules.</summary>
	/// <param name="target">The active UBT target and all its architectures.</param>
	/// <returns>True for a single supported CPU. Intel Macs may only build the Editor.</returns>
	internal static bool SupportsHostTarget(ReadOnlyTargetRules target)
	{
		string architecture = target.Architectures.ToString();
		return target.Platform.ToString() switch
		{
			"Win64" or "Linux" => architecture == "x64",
			"Android" or "IOS" => architecture == "arm64",
			"Mac" => architecture == "arm64" || (target.Type == TargetType.Editor && architecture == "x64"),
			_ => false,
		};
	}

	private static bool UsesSourceCopies(ReadOnlyTargetRules target) =>
		!IsMBTBuild()
		&& !(target.Platform == UnrealTargetPlatform.Android && IsNativeAnalysis())
		&& !UsesNativeBuildPipeline();

	private static void AddHostDefinitions(ModuleRules runtime, ReadOnlyTargetRules target)
	{
		runtime.PublicDefinitions.Add(
			$"UMF_MHT_BUILD_VARIANT={target.Platform}_{target.Configuration}_{target.Architectures}"
		);
		if (
			!target.ProjectDefinitions.Any(definition =>
				definition.StartsWith("MOD_API_BOOTSTRAP=", StringComparison.Ordinal)
			)
		)
		{
			runtime.PublicDefinitions.Add(
				"MOD_API_BOOTSTRAP="
					+ (IsBootstrap() || IsNativeAnalysis() || HasArgument("-UmfDeferLinkedBindings") ? "1" : "0")
			);
		}
	}

	/** @brief <summary>Passes the resolved target and toolchain from a reflected
	 * framework module to UHT.</summary>
	 */
	internal static void ConfigureRuntime(ModuleRules runtime, ReadOnlyTargetRules target, ConfigHierarchy gameMod)
	{
		if (!IsHostTarget(target))
		{
			return;
		}
		AddHostDefinitions(runtime, target);
		if (
			(IsBootstrap() && StockMode() != "Bootstrap")
			|| IsNativeAnalysis()
			|| IsEditorRefresh()
			|| HasArgument("-Mode=GenerateClangDatabase")
			|| (HasArgument("-Mode=JsonExport") && ContractRoot() == null)
		)
		{
			return;
		}
		string root = target.ProjectFile!.Directory.FullName;
		string contextRoot = ContractRoot() ?? Path.Combine(root, "Intermediate", "ModTools", "ModHeaderTool");
		string targets = Path.Combine(contextRoot, "HostTargets");
		bool stockSourceCopies = UsesSourceCopies(target);
		string architecture = target.Architectures.ToString();
		if (!SupportsHostTarget(target))
		{
			throw new BuildException($"Unsupported ModRuntime host target {target.Platform}/{architecture}.");
		}
		ConfigHierarchy GameConfig(UnrealTargetPlatform platform) =>
			ConfigCache.ReadHierarchy(
				ConfigHierarchyType.Game,
				target.ProjectFile.Directory,
				platform,
				target.CustomConfig
			);
		var game = GameConfig(target.Platform);
		const string generalSettings = "/Script/EngineSettings.GeneralProjectSettings";
		game.GetString(generalSettings, "ProjectID", out string projectId);
		game.GetString(generalSettings, "ProjectVersion", out string gameVersion);
		// Reading Game.ini for a cook target does not require its compiler or platform SDK.
		var modBackends = new Dictionary<string, string>();
		foreach (
			var platform in new[]
			{
				UnrealTargetPlatform.Win64,
				UnrealTargetPlatform.Linux,
				UnrealTargetPlatform.Mac,
				UnrealTargetPlatform.IOS,
				UnrealTargetPlatform.Android,
			}
		)
		{
			var packaging = GameConfig(platform);
			bool configured = packaging.GetBool(
				"/Script/UnrealEd.ProjectPackagingSettings",
				"bUseIoStore",
				out bool useIoStore
			);
			modBackends[platform.ToString()] = configured && !useIoStore ? "Pak" : "IoStore";
		}
		string variant = VariantDirectory(targets, target);
		Directory.CreateDirectory(variant);
		string watch = Path.Combine(variant, ".mht-watch.stamp");
		if (stockSourceCopies && ContractRoot() == null && !File.Exists(watch))
		{
			WriteSourceCopy(watch, Encoding.UTF8.GetBytes("UMF watched inputs\n"));
		}
		runtime.ExternalDependencies.Add(watch);
		string path = Path.Combine(variant, "Target.json");
		WriteTarget(runtime, target, architecture, stockSourceCopies, path, projectId, gameVersion, modBackends);
	}

	private static void WriteTarget(
		ModuleRules runtime,
		ReadOnlyTargetRules target,
		string architecture,
		bool stockSourceCopies,
		string path,
		string projectId,
		string gameVersion,
		Dictionary<string, string> modBackends
	)
	{
		string document = JsonSerializer.Serialize(
			new
			{
				game = new
				{
					projectId = Guid.TryParse(projectId, out var id) && id != Guid.Empty ? id.ToString("N") : "",
					version = gameVersion ?? "",
					projectName = target.ProjectFile!.GetFileNameWithoutExtension(),
					modBackends,
				},
				target = new
				{
					name = target.Name,
					type = target.Type.ToString(),
					linkType = target.LinkType.ToString(),
					platform = target.Platform.ToString(),
					configuration = target.Configuration.ToString(),
					architecture,
					stockSourceCopies,
				},
				toolchain = target.Platform == UnrealTargetPlatform.Win64
					? new
					{
						compiler = target.WindowsPlatform.Compiler.ToString(),
						compilerVersion = target.WindowsPlatform.CompilerVersion,
						windowsSdkVersion = target.WindowsPlatform.WindowsSdkVersion,
						msvcDirectory = target.WindowsPlatform.ToolChainDir,
						windowsSdkDirectory = target.WindowsPlatform.WindowsSdkDir,
					}
					: null,
			}
		);
		if (!File.Exists(path) || File.ReadAllText(path) != document)
		{
			File.WriteAllText(path, document);
		}
		runtime.ExternalDependencies.Add(path);
	}

	private static string VariantDirectory(string directory, ReadOnlyTargetRules target) =>
		VariantDirectory(directory, target.Name, target.Platform, target.Configuration, target.Architectures);

	private static string VariantDirectory(
		string directory,
		string target,
		UnrealTargetPlatform platform,
		UnrealTargetConfiguration configuration,
		UnrealArchitectures architectures
	) => Path.Combine(directory, target, platform.ToString(), configuration.ToString(), architectures.ToString());

	private static string ContractRoot() => Environment.GetEnvironmentVariable("UMF_SDK_CONTRACT_ROOT");

	private static bool IsEditorRefresh() => HasArgument("-UmfRefreshEditor");

	private static bool IsBootstrap() =>
		HasArgument("-MHTBootstrap") || NativeBuildFlag("IsBuildingMetadataEditor") || StockMode() == "Bootstrap";

	private static bool IsNativeAnalysis() => NativeBuildFlag("IsRunning") || StockMode() == "Analysis";

	private static string StockMode() =>
		(AppDomain.CurrentDomain.GetData("ModRuntime.StockUbtMode") as AsyncLocal<string>)?.Value;

	private static bool IsMBTBuild() =>
		!string.IsNullOrEmpty(Environment.GetEnvironmentVariable("UMF_MBT_ACTION_EXPORT"));

	private static bool UsesNativeBuildPipeline() =>
		typeof(TargetRules).Assembly.GetType("UnrealBuildTool.PluginBuildAnalysis") != null && !IsMBTBuild();

	private static bool NativeBuildFlag(string name) =>
		typeof(TargetRules).Assembly.GetType("UnrealBuildTool.PluginBuildAnalysis")?.GetProperty(name)?.GetValue(null)
			is true;

	private static bool HasArgument(string argument) =>
		Environment.GetCommandLineArgs().Contains(argument, StringComparer.OrdinalIgnoreCase);

	private static string QuoteCommandPath(string path) => "\"" + path.Replace("%", "%%") + "\"";

	// Split literal $(...) so UBT leaves it alone when it expands build-step variables.
	private static string QuotePosixPath(string path) => "'" + path.Replace("'", "'\\''").Replace("$(", "$''(") + "'";
}
