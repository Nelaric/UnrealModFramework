// Copyright (c) 2026 Nelaric Contributors
using System;
using System.IO;
using System.Reflection;
using System.Text.Json;
using Microsoft.Extensions.Logging;

[assembly: AssemblyMetadata("UnrealBuildTool.CompileActionModifier", "Mod.UHT.NativeCompileActions")]

namespace Mod.UHT;

/// <summary>Supplies generated C++ Hook sources to the current UBT action graph.</summary>
public static class NativeCompileActions
{
	/// <summary>Applies generated Hook inputs to the current UBT compile action graph.</summary>
	/// <param name="request">Path to UBT's compile action request for this target variant.</param>
	/// <param name="logger">Receives the native rewrite tool's diagnostics.</param>
	/// <remarks>Native-tool-owned builds already rewrite their actions. Deferred exports also skip this hook.</remarks>
	public static void Rewrite(string request, ILogger logger)
	{
		using JsonDocument graph = JsonDocument.Parse(File.ReadAllBytes(request));
		JsonElement target = graph.RootElement.GetProperty("Target");
		string project = target.GetProperty("Project").GetString()!;
		string root = Path.GetDirectoryName(project)!;
		if (NativeBuildAnalysis.IsMBTBuild(project) || NativeBuildAnalysis.DefersExports)
		{
			return;
		}
		string hooks = Path.Combine(
			root,
			"Intermediate",
			"ModTools",
			"ModHeaderTool",
			"Generated",
			target.GetProperty("Name").GetString()!,
			target.GetProperty("Platform").GetString()!,
			target.GetProperty("Configuration").GetString()!,
			target.GetProperty("Architecture").GetString()!,
			"Diagnostics",
			"HookSources.json"
		);
		if (!File.Exists(hooks))
		{
			return;
		}
		string tool = FindTool(root);
		MHTProcess.Run(
			logger,
			tool,
			ToolPlatform.Arguments(tool, "build", "rewrite-ue-compile-actions", "--actions", request),
			root,
			600,
			"ModRuntime Hook compile inputs"
		);
	}

	internal static string FindTool(string projectRoot)
	{
		string assembly = Path.GetDirectoryName(typeof(NativeCompileActions).Assembly.Location)!;
		string plugin = ModRuntimeExporter.FindPluginRoot(assembly);
		string unified = ToolPlatform.LocalExecutable(plugin, "ModTool");
		string tool = Environment.GetEnvironmentVariable("UMF_MBT_EXECUTABLE")
			?? (File.Exists(unified) ? unified : ToolPlatform.LocalExecutable(plugin, "ModBuildTool"));
		return Path.GetFullPath(tool, projectRoot);
	}
}
