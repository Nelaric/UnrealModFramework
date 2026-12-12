// Copyright (c) 2026 Nelaric Contributors
using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using EpicGames.Core;
using UnrealBuildBase;

namespace Mod.UHT;

/// <summary>Preserves project compile inputs across a nested installed-engine UBT pass.</summary>
/// <remarks>Analysis restores the original timestamps. A metadata build can replace native outputs
/// and must invalidate the actions that produced them with bootstrap definitions.</remarks>
internal sealed class InstalledBuildInputs : IDisposable
{
	private readonly Dictionary<string, (byte[] Bytes, DateTime Time)> originals = new(ToolPlatform.PathComparer);
	private readonly Dictionary<string, DateTime> outputTimes = new(ToolPlatform.PathComparer);
	private readonly HashSet<string> outputRoots = new(ToolPlatform.PathComparer);
	private readonly bool buildsEditor;

	internal InstalledBuildInputs(
		string project,
		string platform,
		string target,
		string type,
		string configuration,
		bool buildsEditor
	)
	{
		this.buildsEditor = buildsEditor;
		foreach (DirectoryReference root in ProjectRoots(project))
		{
			SaveRoot(root, platform, target, type, configuration);
		}
	}

	internal static IEnumerable<DirectoryReference> ProjectRoots(string project)
	{
		var descriptor = new FileReference(project);
		IEnumerable<FileReference> plugins = PluginsBase.EnumeratePlugins(descriptor);
		if (JsonObject.Read(descriptor).TryGetStringArrayField("AdditionalPluginDirectories", out var additional))
		{
			plugins = plugins.Concat(
				additional.SelectMany(path =>
					PluginsBase.EnumeratePlugins(
						new DirectoryReference(Path.GetFullPath(path, descriptor.Directory.FullName))
					)
				)
			);
		}
		return plugins
			.Select(file => file.Directory)
			.Append(descriptor.Directory)
			.Where(directory => !directory.IsUnderDirectory(Unreal.EngineDirectory))
			.Distinct();
	}

	private void SaveRoot(DirectoryReference root, string platform, string target, string type, string configuration)
	{
		if (buildsEditor)
		{
			outputRoots.Add(Path.Combine(root.FullName, "Binaries", platform));
		}
		foreach (string tree in new[] { "Intermediate/Build", "Intermediate/External/Build" })
		{
			string platformDir = Path.Combine(root.FullName, tree, platform);
			if (buildsEditor)
			{
				outputRoots.Add(platformDir);
			}
			if (!Directory.Exists(platformDir))
			{
				continue;
			}
			foreach (string parent in Directory.EnumerateDirectories(platformDir).Append(platformDir))
			{
				foreach (string app in new[] { target, "Unreal" + type }.Distinct())
				{
					SaveDirectory(Path.Combine(parent, app, configuration));
					if (configuration == "DebugGame")
					{
						SaveDirectory(Path.Combine(parent, app, "Development"));
					}
				}
			}
		}
	}

	// UBT uses the newer of creation and last write time, including cache restores.
	private static DateTime OutputTime(string path)
	{
		var file = new FileInfo(path);
		if (!file.Exists)
		{
			return DateTime.MinValue;
		}
		return file.CreationTimeUtc > file.LastWriteTimeUtc ? file.CreationTimeUtc : file.LastWriteTimeUtc;
	}

	private void SaveDirectory(string directory)
	{
		if (!Directory.Exists(directory))
		{
			return;
		}
		foreach (string pattern in new[] { "*.rsp", "Definitions*.h", "Module.*.cpp" })
		{
			foreach (string file in Directory.EnumerateFiles(directory, pattern, SearchOption.AllDirectories))
			{
				originals.TryAdd(file, (File.ReadAllBytes(file), File.GetLastWriteTimeUtc(file)));
				// MSVC and Clang both name compile response files <output>.rsp.
				if (buildsEditor && file.EndsWith(".rsp", StringComparison.OrdinalIgnoreCase))
				{
					outputTimes[file] = OutputTime(file[..^4]);
				}
			}
		}
	}

	/// <summary>Copies analysis-only forced includes before the outer inputs are restored.</summary>
	/// <param name="arguments">Compiler arguments updated to reference the copies.</param>
	/// <param name="working">Directory used to resolve recorded include paths.</param>
	/// <param name="destination">Directory retaining the analysis definitions.</param>
	internal static void PinDefinitions(List<string> arguments, string working, string destination)
	{
		for (int index = 1; index < arguments.Count; ++index)
		{
			string value = arguments[index];
			bool inline = value.StartsWith("/FI", StringComparison.OrdinalIgnoreCase) && value.Length > 3;
			if (!inline && arguments[index - 1] is not ("-include" or "/FI"))
			{
				continue;
			}
			string path = Path.GetFullPath(inline ? value[3..] : value, working);
			string name = Path.GetFileName(path);
			string portable = path.Replace('\\', '/');
			if (
				name.StartsWith("Definitions.", StringComparison.Ordinal)
				&& name.EndsWith(".h", StringComparison.Ordinal)
				&& (
					portable.Contains("/Intermediate/Build/", StringComparison.OrdinalIgnoreCase)
					|| portable.Contains("/Intermediate/External/Build/", StringComparison.OrdinalIgnoreCase)
				)
			)
			{
				string copy = Path.Combine(destination, name);
				ModRuntimeExporter.WriteFileIfChanged(copy, File.ReadAllBytes(path));
				arguments[index] = inline ? "/FI" + copy : copy;
			}
		}
	}

	public void Dispose()
	{
		// UBT tolerates a one-second difference between an input and the action's output.
		// A fresh prerequisite must clear that window even for the last bootstrap action.
		DateTime afterBuild = DateTime.UtcNow.AddSeconds(2);
		foreach ((string path, var saved) in originals)
		{
			bool changed = !File.Exists(path) || !File.ReadAllBytes(path).AsSpan().SequenceEqual(saved.Bytes);
			bool rebuilt = outputTimes.TryGetValue(path, out DateTime previous) && OutputTime(path[..^4]) != previous;
			if (changed)
			{
				ModRuntimeExporter.WriteFileIfChanged(path, saved.Bytes);
			}
			// The response itself may be byte-identical while its forced includes changed.
			// Never let the outer build reuse an object produced with MOD_API_BOOTSTRAP=1.
			DateTime time = buildsEditor && (changed || rebuilt) ? afterBuild : saved.Time;
			if (File.GetLastWriteTimeUtc(path) != time)
			{
				File.SetLastWriteTimeUtc(path, time);
			}
			FileItem.ResetCachedInfo(path);
		}
		foreach (string root in outputRoots)
		{
			// UBT also caches individual files independently of directory enumeration.
			DirectoryItem.ResetCachedInfo(root);
			if (!Directory.Exists(root))
			{
				continue;
			}
			var options = new EnumerationOptions
			{
				RecurseSubdirectories = true,
				AttributesToSkip = FileAttributes.ReparsePoint,
			};
			foreach (string file in Directory.EnumerateFiles(root, "*", options))
			{
				FileItem.ResetCachedInfo(file);
			}
		}
	}
}
