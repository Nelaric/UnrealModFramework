// Copyright (c) 2026 Nelaric Contributors
using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Security.Cryptography;
using System.Text.Json;
using EpicGames.Core;
using EpicGames.UHT.Utils;
using UnrealBuildBase;

namespace Mod.UHT;

/// <summary>Maps UBT's source copies back to the authored inputs used by libclang.</summary>
internal sealed class StockSourceLayout
{
	private sealed record SourceRoot(string Source, string Copy);

	private sealed record Registration(string File, string RulesHash, SourceRoot[] Roots);

	private readonly SourceRoot[] roots;
	private readonly Dictionary<string, Registration> registrations = new(StringComparer.OrdinalIgnoreCase);
	private static readonly StringComparison PathComparison = OperatingSystem.IsWindows()
		? StringComparison.OrdinalIgnoreCase
		: StringComparison.Ordinal;

	internal StockSourceLayout(string projectRoot, string variant)
	{
		string directory = Path.Combine(projectRoot, "Intermediate", "ModTools", "Sources", variant);
		if (Directory.Exists(directory))
		{
			foreach (string module in Directory.EnumerateDirectories(directory))
			{
				string file = Path.Combine(module, "Sources.json");
				if (File.Exists(file))
				{
					registrations.Add(Path.GetFileName(module), ReadRegistration(file));
				}
			}
		}
		roots = registrations
			.Values.SelectMany(entry => entry.Roots)
			.OrderByDescending(root => root.Copy.Length)
			.ToArray();
	}

	private static Registration ReadRegistration(string path)
	{
		using var document = JsonDocument.Parse(File.ReadAllBytes(path));
		var entry = document.RootElement;
		var registeredRoots = entry
			.GetProperty("roots")
			.EnumerateArray()
			.Select(root => new SourceRoot(
				root.GetProperty("source").GetString()!,
				root.GetProperty("copy").GetString()!
			))
			.ToArray();
		return new Registration(path, entry.GetProperty("rulesHash").GetString()!, registeredRoots);
	}

	internal void ValidateRegistrations(UHTManifest manifest, JsonElement scope, string variant)
	{
		var active = manifest.Modules.ToDictionary(module => module.Name, StringComparer.OrdinalIgnoreCase);
		foreach (JsonElement export in scope.EnumerateArray())
		{
			string name = UBTPreparation.Identifier(export, "name");
			if (!export.GetProperty("hasMarkers").GetBoolean() || !active.TryGetValue(name, out var module))
			{
				continue;
			}
			string rules = Path.Combine(export.GetProperty("sourceDirectory").GetString()!, name + ".Build.cs");
			if (
				registrations.TryGetValue(name, out Registration? registration)
				&& File.Exists(rules)
				&& registration.RulesHash.Equals(
					Convert.ToHexString(SHA256.HashData(File.ReadAllBytes(rules))),
					StringComparison.OrdinalIgnoreCase
				)
				&& UsesCopies(module, registration)
			)
			{
				continue;
			}
			throw new UhtException(
				$"{rules}: error: ModRuntime export module {name} must register its source copies for {variant}. "
					+ "Ensure ExportMetadata.ConfigureExportModule(this, Target, ConditionalAddModuleDirectory); "
					+ "runs at the end of the module rules constructor for this target."
			);
		}
	}

	private static bool UsesCopies(UHTManifest.Module module, Registration registration)
	{
		// A saved registration can match the rules file even when a conditional call was skipped.
		var headers = module
			.ClassesHeaders.Concat(module.PublicHeaders)
			.Concat(module.InternalHeaders)
			.Concat(module.PrivateHeaders);
		return headers.Any(header =>
			registration.Roots.Any(root =>
				Path.GetFullPath(header)
					.StartsWith(
						Path.TrimEndingDirectorySeparator(Path.GetFullPath(root.Copy)) + Path.DirectorySeparatorChar,
						PathComparison
					)
			)
		);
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
		foreach (Registration registration in registrations.Values)
		{
			factory.AddExternalDependency(registration.File);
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
