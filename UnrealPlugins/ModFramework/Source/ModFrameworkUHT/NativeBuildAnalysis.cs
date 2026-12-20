// Copyright (c) 2026 Nelaric Contributors
using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Reflection;
using System.Threading;
using System.Threading.Tasks;
using EpicGames.Core;
using Microsoft.Extensions.Logging;

namespace Mod.UHT;

/// <summary>Uses the current UBT instance to collect compiler inputs for UHT.</summary>
internal static class NativeBuildAnalysis
{
	private static readonly Assembly? UBT = AppDomain
		.CurrentDomain.GetAssemblies()
		.FirstOrDefault(assembly => assembly.GetType("UnrealBuildTool.ModuleRules") != null);
	private static readonly Type? Bridge = UBT?.GetType("UnrealBuildTool.PluginBuildAnalysis");
	private static readonly AsyncLocal<string?> StockMode = new();

	static NativeBuildAnalysis() => AppDomain.CurrentDomain.SetData("ModFramework.StockUbtMode", StockMode);

	internal static bool IsRunning => Bridge?.GetProperty("IsRunning")?.GetValue(null) is true;
	internal static bool IsAvailable => Bridge != null;

	internal static bool DefersExports =>
		IsRunning
		|| StockMode.Value != null
		|| Environment
			.GetCommandLineArgs()
			.Any(arg =>
				arg.Equals("-MHTBootstrap", StringComparison.OrdinalIgnoreCase)
				|| arg.Equals("-UmfRefreshEditor", StringComparison.OrdinalIgnoreCase)
				|| arg.Equals("-UmfPrepareGame", StringComparison.OrdinalIgnoreCase)
			);

	internal static bool IsMBTBuild(string project) =>
		Environment.GetEnvironmentVariable("UMF_MBT_ACTION_EXPORT") is { Length: > 0 } driver
		&& string.Equals(Path.GetFullPath(driver), project, ToolPlatform.PathComparison);

	internal static void BuildMetadataEditor(
		string project,
		string target,
		string targetPlatform,
		ILogger logger,
		bool stock
	)
	{
		if (stock)
		{
			var arguments = new List<string>
			{
				target,
				ToolPlatform.HostPlatform,
				"Development",
				$"-Architecture={ToolPlatform.ArchitectureName}",
				$"-Project={project}",
				"-NoUBTMakefiles",
				"-NoEngineChanges",
				"-NoHotReload",
				"-MHTBootstrap",
			};
			string[] ubtArgv = Environment.GetCommandLineArgs();
			var invocation = new CommandLineArguments(ubtArgv[1..]);
			// Do not pass a cross-compiler selection from the Game to the desktop Editor.
			var options = new List<string> { "-MaxParallelActions=" };
			if (targetPlatform == ToolPlatform.HostPlatform)
			{
				options.AddRange(
					new[] { "-Compiler=", "-CompilerVersion=", "-VCToolchain=", "-VCToolchainVersion=", "-WindowsSDKVersion=" }
				);
			}
			foreach (string option in options)
			{
				if (invocation.TryGetValue(option, out string? value))
				{
					arguments.Add(option + value);
				}
			}
			// Preserve the outer build's explicit IDE isolation when UHT
			// starts the metadata editor in the installed UBT process.
			if (invocation.HasOption("-NoHotReloadFromIDE"))
			{
				arguments.Add("-NoHotReloadFromIDE");
			}
			arguments.AddRange(new[] { "-2022", "-NoUBA", "-NoUBALocal", "-NoDumpSyms" }.Where(invocation.HasOption));
			using var inputs = new InstalledBuildInputs(
				project,
				ToolPlatform.HostPlatform,
				target,
				"Editor",
				"Development"
			);
			RunStock("BuildMode", "Bootstrap", arguments.ToArray(), logger);
			return;
		}
		MethodInfo build =
			Bridge?.GetMethod("BuildMetadataEditor", new[] { typeof(string), typeof(string), typeof(ILogger) })
			?? throw new InvalidOperationException("The current UBT does not expose its Editor metadata build.");
		var buildMetadataEditor = build.CreateDelegate<Action<string, string, ILogger>>();
		buildMetadataEditor(project, target, logger);
	}

	internal static bool TryRun(string[] arguments, ILogger logger, bool stock = false)
	{
		if (stock)
		{
			string? requestedMode = arguments.FirstOrDefault(argument =>
				argument.StartsWith("-Mode=", StringComparison.Ordinal)
			);
			string modeTypeName = requestedMode switch
			{
				"-Mode=GenerateClangDatabase" => "GenerateClangDatabase",
				"-Mode=JsonExport" => "JsonExportMode",
				"-Mode=QueryTargets" => "QueryTargetsMode",
				_ => throw new InvalidOperationException("ModFramework requested an unknown native UBT analysis mode."),
			};
			RunStock(modeTypeName, "Analysis", arguments, logger);
			return true;
		}
		MethodInfo? run = Bridge?.GetMethod("Run", new[] { typeof(string[]), typeof(ILogger) });
		if (run == null)
		{
			return false;
		}
		var runPatchedUbt = run.CreateDelegate<Action<string[], ILogger>>();
		runPatchedUbt(arguments, logger);
		return true;
	}

	private static void RunStock(string typeName, string scope, string[] arguments, ILogger logger)
	{
		if (StockMode.Value != null)
		{
			throw new InvalidOperationException("ModFramework requested nested UBT analysis.");
		}
		Type type =
			UBT?.GetType("UnrealBuildTool." + typeName)
			?? throw new InvalidOperationException($"ModFramework cannot find the {typeName} mode in this UBT.");
		MethodInfo execute =
			type.GetMethod("ExecuteAsync", new[] { typeof(CommandLineArguments), typeof(ILogger) })
			?? throw new InvalidOperationException($"ModFramework cannot run the {typeName} mode in this UBT.");
		FieldInfo? forceGeneratedPath = UBT
			?.GetType("UnrealBuildTool.UEBuildModuleCPP")
			?.GetField(
				"bForceAddGeneratedCodeIncludePath",
				BindingFlags.Static | BindingFlags.Public | BindingFlags.NonPublic
			);
		object? original = forceGeneratedPath?.GetValue(null);
		string? toolsReady = Environment.GetEnvironmentVariable("UMF_NATIVE_TOOLS_READY");
		string? analysis = Environment.GetEnvironmentVariable("UMF_UBT_ANALYSIS");
		StockMode.Value = scope;
		try
		{
			Environment.SetEnvironmentVariable("UMF_NATIVE_TOOLS_READY", "1");
			if (scope == "Analysis")
			{
				Environment.SetEnvironmentVariable("UMF_UBT_ANALYSIS", "1");
			}
			object mode = Activator.CreateInstance(type, nonPublic: true)!;
			var run = execute.CreateDelegate<Func<CommandLineArguments, ILogger, Task<int>>>(mode);
			int result = run(new CommandLineArguments(arguments), logger).GetAwaiter().GetResult();
			if (result != 0)
			{
				throw new InvalidOperationException($"ModFramework {typeName} failed with exit code {result}.");
			}
		}
		finally
		{
			forceGeneratedPath?.SetValue(null, original);
			Environment.SetEnvironmentVariable("UMF_NATIVE_TOOLS_READY", toolsReady);
			Environment.SetEnvironmentVariable("UMF_UBT_ANALYSIS", analysis);
			StockMode.Value = null;
		}
	}
}
