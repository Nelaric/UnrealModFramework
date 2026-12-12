// Copyright (c) 2026 Nelaric Contributors
using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Security.Cryptography;
using System.Text;
using System.Text.Json;
using EpicGames.Core;
using EpicGames.UHT.Tables;
using EpicGames.UHT.Utils;
using Microsoft.Extensions.Logging;
using UnrealBuildBase;

namespace Mod.UHT;

/// <summary>Generates host bindings for compilation in their owning UBT modules.</summary>
[UnrealHeaderTool]
internal static class ModRuntimeExporter
{
	// UHT requires the exporter module to have reflected headers in both targets.
	[UhtExporter(
		Name = "ModRuntime",
		Description = "Generate Mod APIs and register host sources with UBT",
		Options = UhtExporterOptions.Default | UhtExporterOptions.CompileOutput,
		CppFilters = new[] { "*.umfhost.cpp" },
		ModuleName = "ModLoader"
	)]
	private static void Export(IUhtExportFactory factory)
	{
		if (factory.Session.ProjectFile is not string project || factory.PluginModule == null)
		{
			return;
		}
		bool preparing =
			NativeBuildAnalysis.DefersExports
			|| Environment
				.GetCommandLineArgs()
				.Contains("-Mode=GenerateClangDatabase", StringComparer.OrdinalIgnoreCase);
		if (factory.Session.NoOutput || factory.Session.ReferenceMode != UhtReferenceMode.None || preparing)
		{
			if (preparing && Path.GetDirectoryName(factory.Session.Manifest?.ExternalDependenciesFile) is string deps)
			{
				// UBT must run UHT again after a preparation run that skipped MHT.
				factory.AddExternalDependency(Path.Combine(deps, ".mht-deferred"));
			}
			factory.Session.Logger.LogInformation(
				"ModRuntime MHT: skipped for bootstrap, Game preparation, compile-database, or UHT reference/no-output mode."
			);
			return;
		}
		try
		{
			Run(factory, Path.GetFullPath(project));
		}
		catch (Exception exception) when (exception is not UhtException)
		{
			throw new UhtException($"ModRuntime MHT: {exception.Message}");
		}
	}

	private static void Run(IUhtExportFactory factory, string project)
	{
		UHTManifest manifest = factory.Session.Manifest!;
		string[] identities = manifest
			.Modules.SelectMany(module => module.PublicDefines)
			.Where(value => value.StartsWith("UMF_MHT_BUILD_VARIANT=", StringComparison.Ordinal))
			.Select(value => value["UMF_MHT_BUILD_VARIANT=".Length..])
			.Distinct(StringComparer.Ordinal)
			.ToArray();
		if (identities.Length == 0)
		{
			return;
		}
		if (
			identities.Length != 1
			|| identities[0].Split('_', 3) is not [var platform, var configuration, var architecture]
		)
		{
			throw new UhtException("ModRuntime MHT: UBT must report one host build variant.");
		}
		architecture = UBTPreparation.ArchitectureName(architecture);
		string projectRoot = Path.GetDirectoryName(project)!;
		string pluginRoot = FindPluginRoot(factory.PluginModule!.BaseDirectory);
		string tools = Path.Combine(projectRoot, "Intermediate", "ModTools");
		string? contractRoot = Environment.GetEnvironmentVariable("UMF_SDK_CONTRACT_ROOT");
		string mht = contractRoot ?? Path.Combine(tools, "ModHeaderTool");
		string targetName = manifest.TargetName;
		string targetVariant = Path.Combine(targetName, platform, configuration, architecture);
		string variantDirectory = Path.Combine(mht, "HostTargets", targetVariant);
		using JsonDocument rules = ReadJson(Path.Combine(variantDirectory, "Target.json"));
		JsonElement targetRules = rules.RootElement.GetProperty("target");
		bool stock =
			targetRules.TryGetProperty("stockSourceCopies", out var mode) && mode.GetBoolean() && contractRoot == null;
		const int timeout = 600;
		string? metadata = Environment.GetEnvironmentVariable("UMF_METADATA_INPUTS");
		string nativeMetadata = Path.Combine(variantDirectory, "Metadata");
		if (metadata == null && stock && !NativeBuildAnalysis.IsAvailable)
		{
			NativeBuildMetadata.Prepare(
				project,
				factory.Session.EngineDirectory!,
				new(targetName, platform, configuration, architecture),
				factory.Session.Logger,
				stock: true
			);
		}
		if (
			metadata == null
			&& (NativeBuildAnalysis.IsAvailable || stock)
			&& File.Exists(Path.Combine(nativeMetadata, "bundle.sha256"))
		)
		{
			metadata = nativeMetadata;
		}
		if (metadata == null)
		{
			if (contractRoot == null && !factory.Session.FailIfGeneratedCodeChanges)
			{
				// Keep a previously linked identity out of a target with no metadata.
				WriteContentBinding(
					factory,
					Path.Combine(tools, "Sources", targetVariant),
					Path.Combine(mht, "Generated", targetVariant),
					null
				);
			}
			return;
		}
		if (factory.Session.FailIfGeneratedCodeChanges)
		{
			throw new UhtException("ModRuntime MHT: a normal host build requires writable project-generated outputs.");
		}
		string executable = FindExecutable(pluginRoot, projectRoot);
		string options = Path.Combine(metadata, "MetadataOptions.json");
		string blueprintSnapshot = Path.Combine(metadata, "BlueprintExports.json");
		factory.AddExternalDependency(Path.Combine(metadata, "bundle.sha256"));
		AddDependency(factory, project);
		AddDependency(factory, executable);
		AddDependency(factory, options);
		foreach (UHTManifest.Module module in manifest.Modules)
		{
			foreach (
				string header in module
					.ClassesHeaders.Concat(module.PublicHeaders)
					.Concat(module.InternalHeaders)
					.Concat(module.PrivateHeaders)
			)
			{
				AddDependency(factory, header);
			}
		}
		string output = Path.Combine(mht, "Generated", targetVariant);
		Directory.CreateDirectory(variantDirectory);
		using FileStream pipeline = new(
			Path.Combine(variantDirectory, ".pipeline.lock"),
			FileMode.OpenOrCreate,
			FileAccess.ReadWrite,
			FileShare.None,
			1,
			FileOptions.DeleteOnClose
		);
		string? configuredClang = Environment.GetEnvironmentVariable("UMF_MHT_LIBCLANG");
		string clang =
			configuredClang == null ? ToolPlatform.BundledLibClang(pluginRoot) : Resolve(projectRoot, configuredClang);
		var runtime = manifest.Modules.Single(module => module.Name == "ModEnv");
		var modules = UBTPreparation.ReadExportModules(
			factory.Session.Logger,
			factory.Session.EngineDirectory!,
			project,
			targetRules,
			rules.RootElement.GetProperty("toolchain"),
			timeout,
			stock
		);
		var sources = stock ? new StockSourceLayout(projectRoot, targetVariant, manifest, modules) : null;
		sources?.TrackInputs(factory);

		string buildInput = UBTPreparation.PrepareInput(
			factory.Session.Logger,
			factory.Session.EngineDirectory!,
			project,
			variantDirectory,
			(targetName, platform, configuration, architecture),
			modules,
			(runtime.Name, runtime.BaseDirectory),
			ReflectionInventory.Read(factory, sources),
			sources,
			clang,
			timeout
		);
		using JsonDocument input = ReadJson(buildInput);
		JsonElement context = input.RootElement;
		string inputDirectory = Path.GetDirectoryName(buildInput)!;
		string inputProjectPath = RequiredText(context, "project");
		string inputProject = Resolve(inputDirectory, inputProjectPath);
		if (
			!SamePath(inputProject, project)
			|| RequiredText(context, "target") != targetName
			|| RequiredText(context, "platform") != platform
			|| RequiredText(context, "configuration") != configuration
			|| RequiredText(context, "architecture") != architecture
		)
		{
			throw new UhtException(
				$"ModRuntime MHT: build input does not match {targetName}/{platform}/{configuration}/{architecture}: \"{buildInput}\""
			);
		}
		string lifecycleSource = Path.Combine(pluginRoot, "Source", "Runtime", "ModHost", "ModLoader", "Public");
		string lifecycleHeader = Path.Combine(lifecycleSource, "ModInstance.h");
		bool exportLifecycle = manifest.Modules.Any(module =>
			module.PublicHeaders.Any(header => SamePath(header, lifecycleHeader))
		);
		factory.AddExternalDependency(blueprintSnapshot);
		string request = Path.Combine(variantDirectory, "GenerationRequest.json");
		Dictionary<string, object> fields = new()
		{
			["format"] = "UMF.ModHeaderGenerationRequest",
			["schemaVersion"] = 0,
			["buildInput"] = buildInput,
			["outputDirectory"] = output,
			["metadataOptions"] = options,
			["libclang"] = clang,
			["lifecycleSource"] = exportLifecycle ? lifecycleSource : "",
			["blueprintSnapshot"] = blueprintSnapshot,
			["purpose"] = contractRoot != null ? "SdkContract" : "Host",
		};
		WriteFileIfChanged(request, JsonSerializer.SerializeToUtf8Bytes(fields));
		AddDependency(factory, request);
		AddDependency(factory, buildInput);
		if (OptionalText(context, "compilationDatabase") is string compilationDatabase)
		{
			string databasePath = Resolve(projectRoot, compilationDatabase);
			AddDependency(factory, databasePath);
		}
		AddDependency(factory, clang);
		factory.Session.Logger.LogInformation(
			"ModRuntime MHT: generate for {Target}; output {Output}",
			targetName,
			output
		);
		string[] generateArguments = new[] { "header", "generate", "--request", request };
		// A bundled tool replacement can preserve the original archive's
		// timestamps. Record its bytes independently of the UHT file watch.
		string generatorSha256;
		using (var tool = File.OpenRead(executable))
		{
			generatorSha256 = Convert.ToHexString(SHA256.HashData(tool)).ToLowerInvariant();
		}
		MHTProcess.Run(factory.Session.Logger, executable, generateArguments, projectRoot, timeout);
		string generatedManifest = Path.Combine(
			output,
			Path.GetFileNameWithoutExtension(project) + ".generated-artifacts.json"
		);
		if (contractRoot == null)
		{
			RegisterGeneratedDependencies(
				factory,
				generatedManifest,
				context,
				modules,
				Path.Combine(tools, "Sources", targetVariant)
			);
			if (stock)
			{
				string buildTool = NativeCompileActions.FindTool(projectRoot);
				MHTProcess.Run(
					factory.Session.Logger,
					buildTool,
					new[]
					{
						"build",
						"stage-host-sources",
						"--project",
						project,
						"--target",
						targetName,
						"--platform",
						platform,
						"--configuration",
						configuration,
					},
					projectRoot,
					timeout,
					"ModRuntime source copies"
				);
				sources!.RefreshCopies();
			}
		}
		else if (Path.GetDirectoryName(manifest.ExternalDependenciesFile) is string deps)
		{
			// A later host build still has to register and compile its own generated sources.
			factory.AddExternalDependency(Path.Combine(deps, ".mht-deferred"));
		}
		string watch = Path.Combine(variantDirectory, "watch.json");
		WriteFileIfChanged(
			watch,
			JsonSerializer.SerializeToUtf8Bytes(
				new
				{
					format = "UMF.ModHostContextSet",
					schemaVersion = 0,
					project,
					engineDirectory = factory.Session.EngineDirectory,
					generatedManifest,
					generatorSha256,
				}
			)
		);
		factory.AddExternalDependency(watch);
		string stamp = Path.Combine(variantDirectory, ".mht-watch.stamp");
		if (!File.Exists(stamp))
		{
			WriteFileIfChanged(stamp, Encoding.UTF8.GetBytes("UMF watched inputs\n"));
		}
		factory.AddExternalDependency(stamp);
	}

	private static void RegisterGeneratedDependencies(
		IUhtExportFactory factory,
		string manifestPath,
		JsonElement context,
		IReadOnlyList<UBTPreparation.ExportModule> exports,
		string sourceRoot
	)
	{
		string output = Path.GetDirectoryName(manifestPath)!;
		using JsonDocument manifest = ReadJson(manifestPath);
		JsonElement batch = manifest.RootElement;
		if (
			batch.GetProperty("schemaVersion").GetInt32() != 0
			|| RequiredText(batch, "format") != "UMF.GeneratedArtifacts"
			|| RequiredText(batch, "outputLayout") != "Flat"
			|| RequiredText(batch, "status") != "Complete"
			|| batch.GetProperty("unresolvedTypeCount").GetInt32() != 0
		)
		{
			throw new UhtException("ModRuntime MHT: generation did not publish a complete flat manifest.");
		}
		foreach (string key in new[] { "target", "platform", "configuration", "architecture" })
		{
			if (RequiredText(batch, key) != RequiredText(context, key))
			{
				throw new UhtException($"ModRuntime MHT: generated {key} does not match the requested target.");
			}
		}
		AddDependency(factory, manifestPath);
		FileItem.ResetCachedInfo(manifestPath);
		foreach (JsonElement file in batch.GetProperty("generatedFiles").EnumerateArray())
		{
			string path = Resolve(output, RequiredText(file, "path"));
			string relative = Path.GetRelativePath(output, path);
			if (
				Path.IsPathRooted(relative)
				|| relative == "."
				|| relative == ".."
				|| relative.StartsWith(".." + Path.DirectorySeparatorChar, StringComparison.Ordinal)
			)
			{
				throw new UhtException("ModRuntime MHT: generated file escapes the output directory.");
			}
			AddDependency(factory, path);
			FileItem.ResetCachedInfo(path);
		}
		WriteContentBinding(factory, sourceRoot, output, OptionalText(batch, "hostContentDigest"));
		var directories = factory.Session.Manifest!.Modules.ToDictionary(
			module => module.Name,
			module => module.OutputDirectory
		);
		var plainModules = new HashSet<string>(StringComparer.Ordinal);
		// Only an active C++ export owner from UBT can be absent from the UHT manifest.
		// Never infer a module from generated filenames or a stale registration on disk.
		foreach (var module in exports.Where(module => module.CppExports))
		{
			string bindings = Path.Combine(sourceRoot, module.Name, "Bindings");
			if (!Directory.Exists(bindings) || (File.GetAttributes(bindings) & FileAttributes.ReparsePoint) != 0)
			{
				throw new UhtException("ModRuntime: missing registered host binding directory for " + module.Name);
			}
			if (directories.TryAdd(module.Name, bindings))
			{
				plainModules.Add(module.Name);
			}
			else
			{
				// A module that gained a reflected header now compiles its wrappers from UBT's UHT directory.
				foreach (string previous in Directory.EnumerateFiles(bindings, module.Name + ".*.umfhost.cpp"))
				{
					File.Delete(previous);
					FileItem.ResetCachedInfo(previous);
				}
				DirectoryItem.ResetCachedInfo(bindings);
			}
		}
		var wrappers = new Dictionary<string, Dictionary<string, string>>();
		foreach (JsonElement unit in batch.GetProperty("compilationUnits").EnumerateArray())
		{
			string owner = RequiredText(unit, "ownerModule");
			if (RequiredText(unit, "role") == "ClientSource")
			{
				continue;
			}
			if (!directories.ContainsKey(owner))
			{
				throw new UhtException("ModRuntime: generated host has no registered module: " + owner);
			}
			string relative = RequiredText(unit, "source");
			string file = Path.GetFileNameWithoutExtension(relative) + ".umfhost.cpp";
			if (!wrappers.TryGetValue(owner, out var sources))
			{
				wrappers.Add(owner, sources = new());
			}
			string source =
				RequiredText(batch, "platform") != "Android"
					? relative
					: Path.GetRelativePath(Path.Combine(output, "UHT", owner), Path.Combine(output, relative))
						.Replace('\\', '/');
			string implementation = $"#include \"{source}\"\n";
			if (relative.EndsWith(".modhost.cpp", StringComparison.Ordinal))
			{
				string witness = $"UMF_HostBinding_{owner}_{RequiredText(batch, "generationId")}";
				// Android localizes non-JNI symbols and garbage-collects unused sections.
				string retain =
					RequiredText(batch, "platform") == "Android"
						? $"static auto* const Retain_{witness} __attribute__((used, retain)) = &UMF_MOD_HOST_LINK_WITNESS;\n"
						: "";
				implementation =
					$"#define UMF_MOD_HOST_LINK_WITNESS {witness}\n{implementation}{retain}#undef UMF_MOD_HOST_LINK_WITNESS\n";
			}
			sources[file] = implementation;
		}
		// UBT shares its UHT directory between configurations. Keep the compilation unit stable and
		// select its implementation in the variant's include tree. Previously active units compile empty.
		foreach ((string owner, string directory) in directories)
		{
			wrappers.TryGetValue(owner, out var sources);
			if (Directory.Exists(directory))
			{
				foreach (string previous in Directory.EnumerateFiles(directory, owner + ".*.umfhost.cpp"))
				{
					sources ??= new();
					sources.TryAdd(Path.GetFileName(previous), "// No generated host for this target.\n");
				}
			}
			if (sources == null)
			{
				continue;
			}
			foreach ((string file, string content) in sources)
			{
				string relative = $"UHT/{owner}/{file}.inl";
				string include = Path.Combine(output, relative);
				WriteFileIfChanged(include, Encoding.UTF8.GetBytes(content));
				FileItem.ResetCachedInfo(include);
				factory.AddExternalDependency(include);
				string wrapper = Path.Combine(directory, file);
				string code =
					$"#if defined(UMF_MHT_BUILD_VARIANT) && !MOD_API_BOOTSTRAP && __has_include(\"{relative}\")\n#include \"{relative}\"\n#endif\n";
				if (plainModules.Contains(owner))
				{
					WriteFileIfChanged(wrapper, Encoding.UTF8.GetBytes(code));
					factory.AddExternalDependency(wrapper);
				}
				else
				{
					factory.CommitOutput(wrapper, new StringBuilder(code));
				}
				// The stock bootstrap can cache this compile unit while UHT regenerates it.
				FileItem.ResetCachedInfo(wrapper);
			}
			if (plainModules.Contains(owner))
			{
				// UBT already enumerated this directory to discover reflected headers.
				DirectoryItem.ResetCachedInfo(directory);
			}
		}
		foreach (JsonElement input in batch.GetProperty("inputFiles").EnumerateArray())
		{
			AddDependency(factory, RequiredText(input, "path"));
		}
		factory.Session.Logger.LogInformation(
			"ModRuntime MHT: checked complete generation {Generation}",
			RequiredText(batch, "generationId")
		);
	}

	// UBT registers this ordinary source before UHT runs. Its separate
	// .umfhost.cpp action can be deferred without invalidating the loader's
	// metadata-independent objects or its generated reflection code.
	private static void WriteContentBinding(IUhtExportFactory factory, string sourceRoot, string output, string? digest)
	{
		string directory = Path.Combine(sourceRoot, "ModLoader", "ContentBinding");
		if (!Directory.Exists(directory) || (File.GetAttributes(directory) & FileAttributes.ReparsePoint) != 0)
		{
			throw new UhtException("ModRuntime: missing registered ModLoader content binding directory.");
		}
		string path = Path.Combine(directory, "ModLoader.Content.umfhost.cpp");
		string binding = "";
		if (digest != null)
		{
			if (digest.Length != 64 || !digest.All(character => character is >= '0' and <= '9' or >= 'a' and <= 'f'))
			{
				throw new UhtException("ModRuntime: malformed host content digest.");
			}
			string header = Path.Combine(output, "Contract", "ModHostContent.h");
			if (!File.Exists(header))
			{
				throw new UhtException("ModRuntime: missing generated host content header.");
			}
			// ExportMetadata registers this variant's generated root with UBT.
			// A relative traversal can exceed MSVC's limit before normalization.
			binding =
				"#if !MOD_API_BOOTSTRAP\n#include <Contract/ModHostContent.h>\n"
				+ $"#define UMF_EXPECTED_CONTENT_DIGEST TEXT(\"{digest}\")\n"
				+ $"#define UMF_EXPECTED_CONTENT_WITNESS UMF_ContentContract_{digest}\n#endif\n";
		}

		// A legacy generation must also replace the previous variant's digest.
		WriteFileIfChanged(path, Encoding.UTF8.GetBytes(binding + "#include \"ModHostContentBinding.inl\"\n"));
		FileItem.ResetCachedInfo(path);
		factory.AddExternalDependency(path);
	}

	internal static void WriteFileIfChanged(string path, byte[] contents)
	{
		if (File.Exists(path) && File.ReadAllBytes(path).AsSpan().SequenceEqual(contents))
		{
			return;
		}
		Directory.CreateDirectory(Path.GetDirectoryName(path)!);
		string temporary = Path.Combine(Path.GetDirectoryName(path)!, ".mht-" + Guid.NewGuid().ToString("N"));
		try
		{
			File.WriteAllBytes(temporary, contents);
			File.Move(temporary, path, overwrite: true);
		}
		finally
		{
			File.Delete(temporary);
		}
	}

	internal static string FindPluginRoot(string moduleDirectory)
	{
		for (DirectoryInfo? directory = new(moduleDirectory); directory != null; directory = directory.Parent)
		{
			if (File.Exists(Path.Combine(directory.FullName, "ModRuntime.uplugin")))
			{
				return directory.FullName;
			}
		}
		throw new UhtException("ModRuntime MHT: cannot locate ModRuntime.uplugin.");
	}

	private static string FindExecutable(string pluginRoot, string projectRoot)
	{
		string? configured = Environment.GetEnvironmentVariable("UMF_MOD_TOOL_EXECUTABLE");
		if (configured != null)
		{
			string explicitPath = Resolve(projectRoot, configured);
			return File.Exists(explicitPath)
				? explicitPath
				: throw new UhtException($"ModRuntime MHT: executable not found: \"{explicitPath}\"");
		}
		string path = ToolPlatform.LocalExecutable(pluginRoot);
		return File.Exists(path)
			? path
			: throw new UhtException($"ModRuntime MHT: ModTool was not found at \"{path}\". Build ModTool first.");
	}

	private static JsonDocument ReadJson(string path) => JsonDocument.Parse(File.ReadAllText(path));

	private static string Resolve(string root, string path) => Path.GetFullPath(path, root);

	private static bool SamePath(string left, string right) => string.Equals(left, right, ToolPlatform.PathComparison);

	private static string? OptionalText(JsonElement value, string name) =>
		value.ValueKind == JsonValueKind.Object && value.TryGetProperty(name, out _) ? RequiredText(value, name) : null;

	private static string RequiredText(JsonElement value, string name)
	{
		string? text = value.GetProperty(name).GetString();
		if (string.IsNullOrWhiteSpace(text) || text.Any(character => char.IsControl(character) || character == '"'))
		{
			throw new UhtException(
				$"ModRuntime MHT: {name} must be nonempty text without control characters or quotes."
			);
		}
		return text;
	}

	private static void AddDependency(IUhtExportFactory factory, string path)
	{
		if (File.Exists(path))
		{
			factory.AddExternalDependency(Path.GetFullPath(path));
		}
	}
}
