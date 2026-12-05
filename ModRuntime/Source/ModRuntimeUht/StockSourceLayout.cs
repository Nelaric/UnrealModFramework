// Copyright (c) 2026 Nelaric Contributors
using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Text.Json;
using EpicGames.UHT.Utils;
using UnrealBuildBase;

namespace Mod.Uht;

/// <summary>Maps UBT's source copies back to the authored inputs used by libclang.</summary>
internal sealed class StockSourceLayout
{
	private sealed record SourceRoot(string Source, string Copy);

	private readonly SourceRoot[] roots;
	private readonly string[] registrations;
	private static readonly StringComparison PathComparison = OperatingSystem.IsWindows()
		? StringComparison.OrdinalIgnoreCase
		: StringComparison.Ordinal;

	internal StockSourceLayout(string projectRoot, string variant)
	{
		string directory = Path.Combine(projectRoot, "Intermediate", "ModTools", "Sources", variant);
		registrations = Directory.Exists(directory)
			? Directory
				.EnumerateDirectories(directory)
				.Select(module => Path.Combine(module, "Sources.json"))
				.Where(File.Exists)
				.ToArray()
			: Array.Empty<string>();
		roots = registrations.SelectMany(ReadRoots).OrderByDescending(root => root.Copy.Length).ToArray();
	}

	private static IEnumerable<SourceRoot> ReadRoots(string path)
	{
		using var document = JsonDocument.Parse(File.ReadAllBytes(path));
		return document
			.RootElement.GetProperty("roots")
			.EnumerateArray()
			.Select(root => new SourceRoot(
				root.GetProperty("source").GetString()!,
				root.GetProperty("copy").GetString()!
			))
			.ToArray();
	}

	internal string AuthoredPath(string fullPath, string workingDirectory) =>
		MapArgument(Path.GetFullPath(fullPath, workingDirectory));

	internal string MapArgument(string argument)
	{
		foreach (var root in roots)
		{
			foreach (string copy in new[] { root.Copy, root.Copy.Replace('\\', '/') }.Distinct())
			{
				int index = argument.IndexOf(copy, PathComparison);
				int end = index + copy.Length;
				if (index >= 0 && (end == argument.Length || argument[end] is '/' or '\\'))
				{
					return argument[..index] + root.Source + argument[end..];
				}
			}
		}
		return argument;
	}

	internal void TrackInputs(IUhtExportFactory factory)
	{
		foreach (string registration in registrations)
		{
			factory.AddExternalDependency(registration);
		}
	}

	internal void RefreshCopies()
	{
		foreach (var root in roots)
		{
			foreach (string path in Directory.EnumerateFiles(root.Copy, "*", SearchOption.AllDirectories))
			{
				FileItem.ResetCachedInfo(path);
			}
		}
	}
}
