// Copyright (c) 2026 Nelaric Contributors
using System;
using System.IO;
using System.Linq;
using System.Reflection;
using Microsoft.Extensions.Logging;

namespace Mod.Uht;

/// <summary>Uses the current UBT instance to collect compiler inputs for UHT.</summary>
internal static class NativeBuildAnalysis
{
	private static readonly Type? Bridge = AppDomain.CurrentDomain.GetAssemblies()
		.Select(assembly => assembly.GetType("UnrealBuildTool.PluginBuildAnalysis"))
		.FirstOrDefault(type => type != null);

	internal static bool IsRunning => Bridge?.GetProperty("IsRunning")?.GetValue(null) is true;
	internal static bool IsAvailable => Bridge != null;

	internal static bool DefersExports =>
		IsRunning
		|| Environment
			.GetCommandLineArgs()
			.Any(arg =>
				arg.Equals("-MhtBootstrap", StringComparison.OrdinalIgnoreCase)
				|| arg.Equals("-UmfRefreshEditor", StringComparison.OrdinalIgnoreCase)
				|| arg.Equals("-UmfPrepareGame", StringComparison.OrdinalIgnoreCase)
			);

	internal static bool IsMbtBuild(string project) =>
		Environment.GetEnvironmentVariable("UMF_MBT_ACTION_EXPORT") is { Length: > 0 } driver
		&& string.Equals(Path.GetFullPath(driver), project,
			OperatingSystem.IsWindows() ? StringComparison.OrdinalIgnoreCase : StringComparison.Ordinal);

	internal static void BuildMetadataEditor(string project, string target, ILogger logger)
	{
		MethodInfo build = Bridge?.GetMethod("BuildMetadataEditor", new[] { typeof(string), typeof(string), typeof(ILogger) })
			?? throw new InvalidOperationException("The current UBT does not expose its Editor metadata build.");
		build.CreateDelegate<Action<string, string, ILogger>>()(project, target, logger);
	}

	internal static bool TryRun(string[] arguments, ILogger logger)
	{
		MethodInfo? run = Bridge?.GetMethod("Run", new[] { typeof(string[]), typeof(ILogger) });
		if (run == null)
		{
			return false;
		}
		run.CreateDelegate<Action<string[], ILogger>>()(arguments, logger);
		return true;
	}
}
