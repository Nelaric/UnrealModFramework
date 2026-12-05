// Copyright (c) 2026 Nelaric Contributors
using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Reflection;
using System.Text.Json;
using Microsoft.Extensions.Logging;

[assembly: AssemblyMetadata("UnrealBuildTool.TargetPreparer", "Mod.UHT.NativeBuildMetadata")]
[assembly: AssemblyMetadata("UnrealBuildTool.TargetFinalizer", "Mod.UHT.NativeBuildMetadata")]

namespace Mod.UHT;

/// <summary>Supplies the metadata consumed by UHT during the current UE build.</summary>
public static class NativeBuildMetadata
{
	internal sealed record Target(string name, string platform, string configuration, string architecture);

	/// <summary>Records the linked host produced by UBT.</summary>
	public static void FinalizeTarget(string request, ILogger logger)
	{
		using JsonDocument context = JsonDocument.Parse(File.ReadAllBytes(request));
		string project = context.RootElement.GetProperty("project").GetString()!;
		if (NativeBuildAnalysis.IsMBTBuild(project) || NativeBuildAnalysis.DefersExports)
		{
			return;
		}
		Target target = context.RootElement.GetProperty("target").Deserialize<Target>()!;
		if (
			target.platform is not ("Win64" or "Linux" or "LinuxArm64" or "Mac")
			|| target.architecture is not ("x64" or "arm64")
		)
		{
			return;
		}
		string root = Path.GetDirectoryName(project)!;
		string watch = Path.Combine(
			root,
			"Intermediate",
			"ModTools",
			"ModHeaderTool",
			"HostTargets",
			target.name,
			target.platform,
			target.configuration,
			target.architecture,
			"watch.json"
		);
		if (File.Exists(watch))
		{
			string receipt = context.RootElement.GetProperty("receipt").GetString()!;
			MHTProcess.Run(
				logger,
				NativeCompileActions.FindTool(root),
				new[] { "finalize-ue-target", "--contexts", watch, "--ue-target-receipt", receipt },
				root,
				600,
				"ModRuntime linked host"
			);
		}
	}

	/// <summary>Prepares metadata and reports whether bootstrapping changed native build inputs.</summary>
	public static bool Prepare(string request, ILogger logger)
	{
		using JsonDocument context = JsonDocument.Parse(File.ReadAllBytes(request));
		string project = context.RootElement.GetProperty("project").GetString()!;
		string engine = context.RootElement.GetProperty("engine").GetString()!;
		Target target = context.RootElement.GetProperty("target").Deserialize<Target>()!;
		return Prepare(project, engine, target, logger, stock: false);
	}

	internal static bool Prepare(string project, string engine, Target target, ILogger logger, bool stock)
	{
		if (
			NativeBuildAnalysis.IsMBTBuild(project)
			|| NativeBuildAnalysis.DefersExports
			|| !string.IsNullOrEmpty(Environment.GetEnvironmentVariable("UMF_METADATA_INPUTS"))
		)
		{
			return false;
		}

		string root = Path.GetDirectoryName(project)!;
		string tool = NativeCompileActions.FindTool(root);
		DirectoryInfo snapshot = Directory.CreateTempSubdirectory("umf-native-ue-");
		try
		{
			var fields = new Dictionary<string, object>
			{
				["format"] = "UMF.NativeBuildMetadata",
				["schemaVersion"] = 1,
				["project"] = project,
				["engine"] = engine,
				["target"] = target,
				["snapshot"] = snapshot.FullName,
			};
			JsonElement Process(string phase)
			{
				fields["phase"] = phase;
				string path = Path.Combine(snapshot.FullName, "MetadataRequest.json");
				File.WriteAllBytes(path, JsonSerializer.SerializeToUtf8Bytes(fields));
				using MemoryStream output = new();
				MHTProcess.Run(
					logger,
					tool,
					new[] { "process-native-ue-metadata", "--request", path },
					root,
					600,
					"ModRuntime build metadata",
					standardOutput: output
				);
				using JsonDocument result = JsonDocument.Parse(output.ToArray());
				return result.RootElement.Clone();
			}
			if (!Process("discover").GetProperty("hasExports").GetBoolean())
			{
				return false;
			}

			string targetsFile = Path.Combine(snapshot.FullName, "TargetInfo.json");
			if (
				!NativeBuildAnalysis.TryRun(
					new[]
					{
						"-Mode=QueryTargets",
						$"-Project={project}",
						$"-Output={targetsFile}",
						"-IncludeAllTargets",
						"-DontIncludeParentAssembly",
					},
					logger,
					stock
				)
			)
			{
				throw new InvalidOperationException("The current UBT cannot query the metadata producer target.");
			}
			using JsonDocument targets = JsonDocument.Parse(File.ReadAllBytes(targetsFile));
			JsonElement[] entries = targets.RootElement.GetProperty("Targets").EnumerateArray().ToArray();
			var types = entries.ToDictionary(
				entry => entry.GetProperty("Name").GetString()!,
				entry => entry.GetProperty("Type").GetString()!,
				StringComparer.OrdinalIgnoreCase
			);
			string editorName = SelectEditor(entries, target.name, Path.GetFileNameWithoutExtension(project));
			var editor = new Target(
				editorName,
				UBTPreparation.HostPlatform,
				"Development",
				UBTPreparation.HostArchitecture
			);
			fields["editor"] = editor;
			fields["types"] = types;
			if (Process("reuse").GetProperty("ready").GetBoolean())
			{
				return false;
			}

			NativeBuildAnalysis.BuildMetadataEditor(project, editorName, logger, stock);
			fields["before"] = Process("capture");
			ExportEditorMetadata(project, engine, editor.platform, snapshot.FullName, logger);
			Process("import");
			return true;
		}
		finally
		{
			snapshot.Delete(recursive: true);
		}
	}

	private static string SelectEditor(JsonElement[] targets, string target, string project)
	{
		var editors = targets.Where(entry => entry.GetProperty("Type").GetString() == "Editor").ToArray();
		if (editors.Any(entry => entry.GetProperty("Name").GetString() == target))
		{
			return target;
		}
		var defaults = editors
			.Where(entry => entry.TryGetProperty("DefaultTarget", out var flag) && flag.GetBoolean())
			.ToArray();
		if (defaults.Length == 1)
		{
			return defaults[0].GetProperty("Name").GetString()!;
		}
		string conventional = project + "Editor";
		if (editors.Any(entry => entry.GetProperty("Name").GetString() == conventional))
		{
			return conventional;
		}
		if (editors.Length == 1)
		{
			return editors[0].GetProperty("Name").GetString()!;
		}
		throw new InvalidOperationException("ModRuntime requires a project Editor target to collect export metadata.");
	}

	private static void ExportEditorMetadata(
		string project,
		string engine,
		string platform,
		string output,
		ILogger logger
	)
	{
		string binary =
			OperatingSystem.IsWindows() ? "UnrealEditor-Cmd.exe"
			: OperatingSystem.IsMacOS() ? "UnrealEditor.app/Contents/MacOS/UnrealEditor"
			: "UnrealEditor";
		string executable = Path.Combine(engine, "Binaries", platform, binary);
		var arguments = new List<string>
		{
			project,
			"-run=ModExportBlueprints",
			$"-ExportScope={Path.Combine(output, "ExportScope.json")}",
			$"-Output={Path.Combine(output, "BlueprintExports.json")}",
			$"-OptionsOutput={Path.Combine(output, "MetadataOptions.json")}",
			"-unattended",
			"-nullrhi",
			"-nosound",
			"-nosplash",
			"-SkipCompile",
			"-noP4",
			"-stdout",
			"-FullStdOutLogOutput",
			"-ddc=InstalledNoZenLocalFallback",
		};
		if (OperatingSystem.IsMacOS())
		{
			arguments.AddRange(new[] { "-skipminspeccheck", "-buildmachine", "-notracethreading" });
		}
		MHTProcess.Run(
			logger,
			executable,
			arguments,
			Path.GetDirectoryName(project)!,
			600,
			"UE Editor export metadata"
		);
	}
}
