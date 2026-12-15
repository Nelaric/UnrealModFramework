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
	private readonly List<Registration> registrations = new();
	private static readonly StringComparison PathComparison = ToolPlatform.PathComparison;

	internal StockSourceLayout(
		string projectRoot,
		string variant,
		UHTManifest manifest,
		IEnumerable<UBTPreparation.ExportModule> modules
	)
	{
		string directory = Path.Combine(projectRoot, "Intermediate", "ModTools", "Sources", variant);
		var reflected = manifest.Modules.ToDictionary(module => module.Name, StringComparer.OrdinalIgnoreCase);
		foreach (var module in modules.Where(module => module.CppExports))
		{
			string file = Path.Combine(directory, module.Name, "Sources.json");
			var registration = File.Exists(file) ? ReadRegistration(file) : null;
			if (
				registration == null
				|| !registration.RulesHash.Equals(
					Convert.ToHexString(SHA256.HashData(File.ReadAllBytes(module.Rules))),
					StringComparison.OrdinalIgnoreCase
				)
				|| (reflected.TryGetValue(module.Name, out var reflection) && !UsesCopies(reflection, registration))
			)
			{
				throw new UhtException(
					$"{module.Rules}: error: ModFramework export module {module.Name} must register its source copies for {variant}. "
						+ "Ensure ExportMetadata.ConfigureExportModule(this, Target, ConditionalAddModuleDirectory); "
						+ "runs at the end of the module rules constructor for this target."
				);
			}
			registrations.Add(registration);
		}
		roots = registrations.SelectMany(entry => entry.Roots).OrderByDescending(root => root.Copy.Length).ToArray();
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

	private static bool UsesCopies(UHTManifest.Module module, Registration registration)
	{
		// A saved registration can match the rules file even when a conditional call was skipped.
		var headers = module
			.ClassesHeaders.Concat(module.PublicHeaders)
			.Concat(module.InternalHeaders)
			.Concat(module.PrivateHeaders);
		foreach (string header in headers)
		{
			foreach (SourceRoot root in registration.Roots)
			{
				string headerPath = Path.GetFullPath(header);
				string copiedRoot = Path.GetFullPath(root.Copy);
				string copiedRootPrefix = Path.TrimEndingDirectorySeparator(copiedRoot) + Path.DirectorySeparatorChar;
				if (headerPath.StartsWith(copiedRootPrefix, PathComparison))
				{
					return true;
				}
			}
		}
		return false;
	}

	internal string AuthoredPath(string fullPath, string workingDirectory) =>
		MapArgument(Path.GetFullPath(fullPath, workingDirectory));

	internal string MapArgument(string argument)
	{
		foreach (var root in roots)
		{
			foreach (string copy in new[] { root.Copy, root.Copy.Replace('\\', '/') }.Distinct())
			{
				int copyStart = argument.IndexOf(copy, PathComparison);
				if (copyStart < 0)
				{
					continue;
				}
				int copyEnd = copyStart + copy.Length;
				if (copyEnd == argument.Length || argument[copyEnd] is '/' or '\\')
				{
					return argument[..copyStart] + root.Source + argument[copyEnd..];
				}
			}
		}
		return argument;
	}

	internal void TrackInputs(IUhtExportFactory factory)
	{
		foreach (Registration registration in registrations)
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
