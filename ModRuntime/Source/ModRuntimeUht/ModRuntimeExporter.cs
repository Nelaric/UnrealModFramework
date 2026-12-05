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

namespace Mod.Uht;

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
		string projectRoot = Path.GetDirectoryName(project)!;
		string pluginRoot = FindPluginRoot(factory.PluginModule!.BaseDirectory);
		string tools = Path.Combine(projectRoot, "Intermediate", "ModTools");
		string? contractRoot = Environment.GetEnvironmentVariable("UMF_SDK_CONTRACT_ROOT");
		string mht = contractRoot ?? Path.Combine(tools, "ModHeaderTool");
		AddDependency(factory, Path.ChangeExtension(project, ".modexport"));
		UHTManifest manifest = factory.Session.Manifest!;
		string targetName = manifest.TargetName;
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
			|| identities[0].Split('_') is not [var platform, var configuration, var architecture]
		)
		{
			throw new UhtException("ModRuntime MHT: UBT must report one host build variant.");
		}
		string targetVariant = Path.Combine(targetName, platform, configuration, architecture);
		string variantDirectory = Path.Combine(mht, "HostTargets", targetVariant);
		using JsonDocument rules = ReadJson(Path.Combine(variantDirectory, "Target.json"));
		JsonElement targetRules = rules.RootElement.GetProperty("target");
		bool stock =
			targetRules.TryGetProperty("stockSourceCopies", out var mode) && mode.GetBoolean() && contractRoot == null;
		var sources = stock ? new StockSourceLayout(projectRoot, targetVariant) : null;
		const int timeout = 600;
		string? executable = stock ? FindExecutable(pluginRoot, projectRoot) : null;
		using JsonDocument? exportScope =
			executable == null
				? null
				: UbtPreparation.DiscoverModules(factory.Session.Logger, executable, project, timeout);
		if (sources != null)
		{
			sources.ValidateRegistrations(manifest, exportScope!.RootElement, targetVariant);
			sources.TrackInputs(factory);
			factory.AddExternalDependency(Path.Combine(variantDirectory, "source-modules.json"));
		}
		string? metadata = Environment.GetEnvironmentVariable("UMF_METADATA_INPUTS");
		string nativeMetadata = Path.Combine(variantDirectory, "Metadata");
		if (metadata == null && stock)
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
			return;
		}
		if (factory.Session.FailIfGeneratedCodeChanges)
		{
			throw new UhtException("ModRuntime MHT: a normal host build requires writable project-generated outputs.");
		}
		executable ??= FindExecutable(pluginRoot, projectRoot);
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
		string? configuredClang =
			Environment.GetEnvironmentVariable("UMF_MHT_LIBCLANG")
			?? UbtPreparation.FindHostLibClang(pluginRoot, factory);
		string? clang = configuredClang == null ? null : Resolve(projectRoot, configuredClang);
		using JsonDocument blueprints = ReadJson(blueprintSnapshot);
		bool legacyOwners =
			!targetRules.TryGetProperty("legacyExportRules", out JsonElement legacy) || legacy.GetBoolean();
		(string Name, string Directory)? blueprintBinding = null;
		if (!legacyOwners)
		{
			var runtime = manifest.Modules.Single(module => module.Name == "ModAPI");
			blueprintBinding = (runtime.Name, runtime.BaseDirectory);
		}
		string buildInput = UbtPreparation.PrepareInput(
			factory.Session.Logger,
			factory.Session.EngineDirectory!,
			project,
			variantDirectory,
			(targetName, platform, configuration, architecture),
			executable,
			blueprints.RootElement.GetProperty("types"),
			blueprintBinding,
			ReflectionInventory.Read(factory, sources),
			sources,
			clang,
			timeout,
			exportScope?.RootElement
		);
		using JsonDocument input = ReadJson(buildInput);
		JsonElement context = input.RootElement;
		string inputProject = Resolve(Path.GetDirectoryName(buildInput)!, RequiredText(context, "project"));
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
		string lifecycleSource = Path.Combine(pluginRoot, "Source", "Runtime", "ModLoader", "Public");
		string lifecycleHeader = Path.Combine(lifecycleSource, "ModInstance.h");
		bool exportLifecycle = manifest.Modules.Any(module =>
			module.PublicHeaders.Any(header => SamePath(header, lifecycleHeader))
		);
		factory.AddExternalDependency(blueprintSnapshot);
		string request = Path.Combine(variantDirectory, "GenerationRequest.json");
		Dictionary<string, object> fields = new()
		{
			["format"] = "UMF.ModHeaderGenerationRequest",
			["schemaVersion"] = 1,
			["buildInput"] = buildInput,
			["outputDirectory"] = output,
			["metadataOptions"] = options,
			["libclang"] = clang ?? "",
			["lifecycleSource"] = exportLifecycle ? lifecycleSource : "",
			["blueprintSnapshot"] = blueprintSnapshot,
		};
		fields["hostCompiler"] = "UBT";
		if (contractRoot != null)
		{
			fields["purpose"] = "SdkContract";
		}
		string sourceTool =
			Environment.GetEnvironmentVariable("UMF_MOD_SOURCE_TOOL_EXECUTABLE")
			?? LocalExecutable(pluginRoot, "ModSourceTool");
		fields["sourceTool"] = Resolve(projectRoot, sourceTool);
		WriteFileIfChanged(request, JsonSerializer.SerializeToUtf8Bytes(fields));
		AddDependency(factory, request);
		AddDependency(factory, buildInput);
		foreach (string key in new[] { "compilationDatabase" })
		{
			if (OptionalText(context, key) is string path)
			{
				AddDependency(factory, Resolve(projectRoot, path));
			}
		}
		if (clang != null)
		{
			AddDependency(factory, clang);
		}
		factory.Session.Logger.LogInformation(
			"ModRuntime MHT: generate for {Target}; output {Output}",
			targetName,
			output
		);
		MhtProcess.Run(factory.Session.Logger, executable, new[] { "generate", request }, projectRoot, timeout);
		string generatedManifest = Path.Combine(
			output,
			Path.GetFileNameWithoutExtension(project) + ".generated-artifacts.json"
		);
		if (contractRoot == null)
		{
			RegisterGeneratedDependencies(factory, generatedManifest, context);
			if (stock)
			{
				MhtProcess.Run(
					factory.Session.Logger,
					NativeCompileActions.FindTool(projectRoot),
					new[]
					{
						"stage-ue-host-sources",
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
					schemaVersion = 1,
					project,
					engineDirectory = factory.Session.EngineDirectory,
					contexts = new Dictionary<string, string>(),
					generatedManifest,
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
		JsonElement context
	)
	{
		string output = Path.GetDirectoryName(manifestPath)!;
		using JsonDocument manifest = ReadJson(manifestPath);
		JsonElement batch = manifest.RootElement;
		if (
			batch.GetProperty("schemaVersion").GetInt32() != 5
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
			byte[] contents = File.ReadAllBytes(path);
			string hash = Convert.ToHexString(SHA256.HashData(contents)).ToLowerInvariant();
			if (hash != RequiredText(file, "contentHash"))
			{
				throw new UhtException($"ModRuntime MHT: generated file hash mismatch: \"{path}\"");
			}
			AddDependency(factory, path);
			FileItem.ResetCachedInfo(path);
		}
		var modules = factory.Session.Manifest!.Modules.ToDictionary(module => module.Name);
		var wrappers = new Dictionary<string, Dictionary<string, string>>();
		foreach (JsonElement unit in batch.GetProperty("compilationUnits").EnumerateArray())
		{
			string owner = RequiredText(unit, "ownerModule");
			if (RequiredText(unit, "role") == "ClientSource")
			{
				continue;
			}
			if (!modules.TryGetValue(owner, out var module))
			{
				throw new UhtException("ModRuntime: generated host requires a UHT module: " + owner);
			}
			string relative = RequiredText(unit, "source");
			string file = Path.GetFileNameWithoutExtension(relative) + ".umfhost.cpp";
			if (!wrappers.TryGetValue(module.Name, out var sources))
			{
				wrappers.Add(module.Name, sources = new());
			}
			string implementation = $"#include \"{relative}\"\n";
			if (relative.EndsWith(".modhost.cpp", StringComparison.Ordinal))
			{
				string witness = $"UMF_HostBinding_{owner}_{RequiredText(batch, "generationId")}";
				implementation =
					$"#define UMF_MOD_HOST_LINK_WITNESS {witness}\n{implementation}#undef UMF_MOD_HOST_LINK_WITNESS\n";
			}
			sources[file] = implementation;
		}
		// UBT shares its UHT directory between configurations. Keep the compilation unit stable and
		// select its implementation in the variant's include tree. Previously active units compile empty.
		foreach (var module in modules.Values)
		{
			wrappers.TryGetValue(module.Name, out var sources);
			if (Directory.Exists(module.OutputDirectory))
			{
				foreach (
					string previous in Directory.EnumerateFiles(module.OutputDirectory, module.Name + "*.umfhost.cpp")
				)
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
				string relative = $"Uht/{module.Name}/{file}.inl";
				string include = Path.Combine(output, relative);
				WriteFileIfChanged(include, Encoding.UTF8.GetBytes(content));
				FileItem.ResetCachedInfo(include);
				factory.AddExternalDependency(include);
				factory.CommitOutput(
					Path.Combine(module.OutputDirectory, file),
					new StringBuilder(
						$"#if defined(UMF_MHT_BUILD_VARIANT) && !MOD_API_BOOTSTRAP && __has_include(\"{relative}\")\n#include \"{relative}\"\n#endif\n"
					)
				);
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
		string? configured = Environment.GetEnvironmentVariable("UMF_MHT_EXECUTABLE");
		if (configured != null)
		{
			string path = Resolve(projectRoot, configured);
			return File.Exists(path)
				? path
				: throw new UhtException($"ModRuntime MHT: executable not found: \"{path}\"");
		}
		string suffix = OperatingSystem.IsWindows() ? ".exe" : "";
		string packaged = Path.Combine(pluginRoot, "Binaries", "ThirdParty", "ModHeaderTool");
		IEnumerable<string> PackagedTools(string platform) =>
			new[]
			{
				Path.Combine(packaged, platform, "MHT" + suffix),
				Path.Combine(packaged, platform, "ModHeaderTool" + suffix),
			};
		string host = UbtPreparation.HostPlatform;
		var candidates = PackagedTools(host).Append(LocalExecutable(pluginRoot, "ModHeaderTool"));
		if (host == "LinuxArm64")
		{
			// Older single-architecture packages used the same directory for both Linux hosts.
			candidates = candidates.Concat(PackagedTools("Linux"));
		}
		foreach (string candidate in candidates)
		{
			if (File.Exists(candidate))
			{
				return candidate;
			}
		}
		throw new UhtException("ModRuntime MHT: build the native tool and set UMF_MHT_EXECUTABLE to its path.");
	}

	private static JsonDocument ReadJson(string path) => JsonDocument.Parse(File.ReadAllText(path));

	private static string Resolve(string root, string path) => Path.GetFullPath(path, root);

	internal static string LocalExecutable(string pluginRoot, string tool) =>
		Path.Combine(pluginRoot, "Tools", "build", tool, OperatingSystem.IsWindows() ? tool + ".exe" : tool);

	private static bool SamePath(string left, string right) =>
		string.Equals(
			left,
			right,
			OperatingSystem.IsWindows() ? StringComparison.OrdinalIgnoreCase : StringComparison.Ordinal
		);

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
