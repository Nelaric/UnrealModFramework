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

	/// <summary>Configures native tool builds, MHT input tracking, and UBT host generation.</summary>
	/// <param name="target">The host target rules.</param>
	/// <param name="buildNativeTools">Whether to build the native tools in a pre-build step.</param>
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
		target.ProjectDefinitions.Add("UMF_MHT_TARGET_CONFIGURATION=" + target.Configuration);
		bool deferBindings =
			bootstrap || IsNativeAnalysis() || IsEditorRefresh() || HasArgument("-UmfDeferLinkedBindings");
		target.ProjectDefinitions.Add("MOD_API_BOOTSTRAP=" + (deferBindings ? "1" : "0"));
		const string moduleArgument = "-ModExportModules=";
		string selected = Environment
			.GetCommandLineArgs()
			.FirstOrDefault(arg => arg.StartsWith(moduleArgument, StringComparison.Ordinal));
		if (selected != null)
		{
			target.DisableUnityBuildForModules = (target.DisableUnityBuildForModules ?? Array.Empty<string>())
				.Union(selected[moduleArgument.Length..].Split('+', StringSplitOptions.RemoveEmptyEntries))
				.ToArray();
		}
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
			// CALL expands percent escapes a second time.
			string command = OperatingSystem.IsWindows()
				? $"call {QuoteCommandPath(buildScript.Replace("%", "%%"))} --target ModRuntimeUHTTools || exit /b 1"
				: GetUnixToolsBuildCommand(tools, buildScript, target.Type == TargetType.Editor);
			target.PreBuildSteps.Add(command);
		}
		string configured = Environment.GetEnvironmentVariable("UMF_MBT_EXECUTABLE");
		string mbt = Path.GetFullPath(
			configured
				?? Path.Combine(
					tools,
					"build",
					"ModBuildTool",
					OperatingSystem.IsWindows() ? "ModBuildTool.exe" : "ModBuildTool"
				),
			root
		);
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
		target.PreBuildSteps.Add($"{Quote(mbt)} refresh-ue-watches --contexts {Quote(contexts)}");
		string receipt = TargetReceipt
			.GetDefaultPath(project.Directory, target.Name, target.Platform, target.Configuration, target.Architectures)
			.FullName;
		// These desktop receipts identify one PE, ELF or Mach-O image per owner.
		// Compilation itself uses the same UHT CompileOutput path for every target.
		if (
			target.Platform.ToString() is "Win64" or "Linux" or "LinuxArm64" or "Mac"
			&& target.Architectures.ToString() is "x64" or "arm64"
		)
		{
			target.PostBuildSteps.Add(
				$"{Quote(mbt)} finalize-ue-target --contexts {Quote(contexts)} --ue-target-receipt {Quote(receipt)}"
			);
		}
		if (target.Platform.IsInGroup(UnrealPlatformGroup.Apple))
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

	/// <summary>Accepts existing host module rules during migration to automatic linkage.</summary>
	public static void ConfigureHost(ModuleRules owner, ReadOnlyTargetRules target)
	{
		if (
			!owner.PublicDependencyModuleNames.Contains("ModAPI")
			&& !owner.PrivateDependencyModuleNames.Contains("ModAPI")
		)
		{
			owner.PrivateDependencyModuleNames.Add("ModAPI");
		}
	}

	/// <summary>Accepts legacy External rules for projects migrating to automatic host linkage.</summary>
	public static void ConfigureHostLibrary(ModuleRules libraryModule, ReadOnlyTargetRules target, string owner)
	{
		libraryModule.Type = ModuleType.External;
	}

	/// <summary>Supplies the dependencies and compile actions used by an exporting module.</summary>
	public static void ConfigureExportModule(ModuleRules owner, ReadOnlyTargetRules target)
	{
		ConfigureHost(owner, target);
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
	}

	/// <summary>Registers the source copies compiled by an unmodified UBT.</summary>
	public static void ConfigureExportModule(
		ModuleRules owner,
		ReadOnlyTargetRules target,
		Func<DirectoryReference, bool> addModuleDirectory
	)
	{
		ConfigureExportModule(owner, target);
		if (!IsHostTarget(target) || UsesNativeBuildPipeline() || IsMBTBuild())
		{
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
		DirectoryReference projectDirectory = target.ProjectFile!.Directory;
		string variant = VariantDirectory(
			Path.Combine(projectDirectory.FullName, "Intermediate", "ModTools", "Sources"),
			target
		);
		string module = Path.Combine(variant, owner.Name);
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
			// UBT establishes these include paths during module construction, before it runs the pre-build step.
			foreach (string directory in new[] { "Public", "Classes", "Internal" })
			{
				if (Directory.Exists(Path.Combine(copy.Source.FullName, directory)))
				{
					Directory.CreateDirectory(Path.Combine(copy.Copy.FullName, directory));
				}
			}
		}
		string empty = Path.Combine(module, "Default");
		Directory.CreateDirectory(empty);
		foreach (Type key in defaults.Keys.ToArray())
		{
			defaults[key] = new DirectoryReference(empty);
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

	/// <summary>Passes the resolved target and toolchain from a reflected framework module to UHT.</summary>
	internal static void ConfigureRuntime(ModuleRules runtime, ReadOnlyTargetRules target)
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
		string variant = VariantDirectory(Path.Combine(contextRoot, "HostTargets"), target);
		Directory.CreateDirectory(variant);
		string scope = Path.ChangeExtension(target.ProjectFile.FullName, ".modexport");
		if (File.Exists(scope))
		{
			runtime.ExternalDependencies.Add(scope);
		}
		string watch = Path.Combine(variant, ".mht-watch.stamp");
		bool stockSourceCopies = !UsesNativeBuildPipeline() && !IsMBTBuild();
		if (stockSourceCopies && ContractRoot() == null && !File.Exists(watch))
		{
			WriteSourceCopy(watch, Encoding.UTF8.GetBytes("UMF watched inputs\n"));
		}
		runtime.ExternalDependencies.Add(watch);
		if (target.Architectures.Architectures.Count != 1)
		{
			throw new BuildException("ModRuntime host generation requires a single architecture.");
		}
		string path = Path.Combine(variant, "Target.json");
		var game = ConfigCache.ReadHierarchy(ConfigHierarchyType.Game, target.ProjectFile.Directory, target.Platform);
		const string generalSettings = "/Script/EngineSettings.GeneralProjectSettings";
		game.GetString(generalSettings, "ProjectID", out string projectId);
		game.GetString(generalSettings, "ProjectVersion", out string gameVersion);
		var modBackends = new Dictionary<string, string>();
		foreach (
			var platform in new[]
			{
				UnrealTargetPlatform.Win64,
				UnrealTargetPlatform.Linux,
				UnrealTargetPlatform.LinuxArm64,
				UnrealTargetPlatform.Mac,
			}
		)
		{
			var packaging = ConfigCache.ReadHierarchy(ConfigHierarchyType.Game, target.ProjectFile.Directory, platform);
			packaging.GetBool("/Script/UnrealEd.ProjectPackagingSettings", "bUseIoStore", out bool useIoStore);
			modBackends[platform.ToString()] = useIoStore ? "IoStore" : "Pak";
		}
		string document = JsonSerializer.Serialize(
			new
			{
				game = new
				{
					projectId = projectId ?? "",
					version = gameVersion ?? "",
					projectName = target.ProjectFile.GetFileNameWithoutExtension(),
					modBackends,
				},
				target = new
				{
					name = target.Name,
					type = target.Type.ToString(),
					linkType = target.LinkType.ToString(),
					platform = target.Platform.ToString(),
					configuration = target.Configuration.ToString(),
					architecture = target.Architecture.ToString(),
					stockSourceCopies,
					legacyExportRules = target.ProjectDefinitions.Any(definition =>
						definition.StartsWith("UMF_MHT_TARGET_CONFIGURATION=", StringComparison.Ordinal)
					),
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

	private static string GetUnixToolsBuildCommand(string toolsDirectory, string buildScript, bool buildSDKTool)
	{
		string finder = Path.Combine(toolsDirectory, "FindCMake.sh");
		string sdk = buildSDKTool ? $"sh {QuotePosixPath(buildScript)} --target ModSDKTool || exit $?; " : "";
		return $"if [ -n \"$UMF_CMAKE_EXECUTABLE\" ] || [ -f {QuotePosixPath(finder)} ] || command -v cmake >/dev/null 2>&1; then "
			+ $"sh {QuotePosixPath(buildScript)} --target ModRuntimeUHTTools || exit $?; "
			+ sdk
			+ "else echo 'ModRuntime: skipping native tool build because CMake is unavailable.'; fi";
	}

	// Split literal $(...) so UBT leaves it alone when it expands build-step variables.
	private static string QuotePosixPath(string path) => "'" + path.Replace("'", "'\\''").Replace("$(", "$''(") + "'";
}
