// Copyright (c) 2026 Nelaric Contributors
using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Reflection;
using System.Text.Json;
using Microsoft.Extensions.Logging;

[assembly: AssemblyMetadata("UnrealBuildTool.ModuleRulesModifier", "Mod.UHT.NativeBuildModules")]

namespace Mod.UHT;

/// <summary>Describes the dependencies needed by modules that declare exports.</summary>
public static class NativeBuildModules
{
	private static readonly HashSet<string> PreparedTools = new(StringComparer.Ordinal);

	/// <summary>Finds exporting modules and supplies their native UBT rules.</summary>
	public static string Discover(string project, ILogger logger)
	{
		string root = Path.GetDirectoryName(project)!;
		string assembly = Path.GetDirectoryName(typeof(NativeBuildModules).Assembly.Location)!;
		string plugin = ModRuntimeExporter.FindPluginRoot(assembly);
		string headerTool = Path.GetFullPath(
			Environment.GetEnvironmentVariable("UMF_MHT_EXECUTABLE")
				?? ModRuntimeExporter.LocalExecutable(plugin, "ModHeaderTool"),
			root
		);
		PrepareTools(plugin, root, headerTool, logger);
		using MemoryStream output = new();
		MHTProcess.Run(
			logger,
			headerTool,
			new[] { "discover-build-rules", project },
			root,
			600,
			"ModRuntime export modules",
			standardOutput: output
		);
		using JsonDocument modules = JsonDocument.Parse(output.ToArray());
		return JsonSerializer.Serialize(
			modules
				.RootElement.EnumerateArray()
				.Where(module => module.GetProperty("hasMarkers").GetBoolean())
				.Select(module => new
				{
					name = module.GetProperty("name").GetString(),
					publicDependencies = new[] { "ExportMetadata" },
					privateDependencies = new[] { "ModAPI" },
					addModuleIncludePath = true,
					disableUnity = true,
				})
		);
	}

	private static void PrepareTools(string plugin, string projectRoot, string headerTool, ILogger logger)
	{
		lock (PreparedTools)
		{
			if (PreparedTools.Contains(plugin))
			{
				return;
			}
			bool missing =
				!File.Exists(headerTool)
				|| !File.Exists(NativeCompileActions.FindTool(projectRoot))
				|| !File.Exists(ModRuntimeExporter.LocalExecutable(plugin, "ModSourceTool"));
			string cache = OperatingSystem.IsMacOS() ? ".cmake-appleclang" : ".cmake";
			if (missing || File.Exists(Path.Combine(plugin, "Tools", "build", cache, "CMakeCache.txt")))
			{
				BuildTools(plugin, missing, logger);
			}
			PreparedTools.Add(plugin);
		}
	}

	private static void BuildTools(string plugin, bool setup, ILogger logger)
	{
		string tools = Path.Combine(plugin, "Tools");
		string[] options = setup
			? new[] { "--setup", "--jobs", "4" }
			: new[] { "--target", "ModRuntimeUHTTools", "--jobs", "4" };
		const int timeout = 600;
		if (OperatingSystem.IsWindows())
		{
			string command = Path.Combine(Environment.SystemDirectory, "cmd.exe");
			string script = Path.Combine(tools, "Build.bat").Replace("%", "%%", StringComparison.Ordinal);
			MHTProcess.Run(
				logger,
				command,
				new[] { "/d", "/v:off", "/c", "call", script }.Concat(options).ToArray(),
				tools,
				timeout,
				"ModRuntime native tools"
			);
			return;
		}
		MHTProcess.Run(
			logger,
			"/bin/sh",
			new[] { Path.Combine(tools, "Build.sh") }.Concat(options).ToArray(),
			tools,
			timeout,
			"ModRuntime native tools"
		);
	}
}
