// Copyright (c) 2026 Nelaric Contributors
using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Security.Cryptography;
using System.Text;
using UnrealBuildTool;

/// <summary>Runtime dependencies for ModContentCache. All content production paths support cooked games.</summary>
public class ModContentCache : ModuleRules
{
	public ModContentCache(ReadOnlyTargetRules Target)
		: base(Target)
	{
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
		PublicDependencyModuleNames.AddRange(new[] { "Core", "ModContentFormat" });
		AddEngineThirdPartyPrivateStaticDependencies(Target, "OpenSSL");
		if (Target.Platform == UnrealTargetPlatform.Win64)
		{
			PublicSystemLibraries.Add("Crypt32.lib");
		}
	}
}

/// <summary>Records the source inputs of each native encoder when UBT evaluates the module.</summary>
internal sealed class ModContentBuildInputs
{
	readonly ModuleRules owner;
	readonly string configuration;
	readonly string[] shared;
	readonly Dictionary<string, byte[]> digests = new(StringComparer.Ordinal);

	public ModContentBuildInputs(ModuleRules owner, ReadOnlyTargetRules target, params string[] shared)
	{
		this.owner = owner;
		configuration = $"{target.Type}/{target.Configuration}";
		this.shared = shared;
	}

	// Keep the private definitions independent of checkout paths, host
	// newline conventions, timestamps and directory enumeration order.
	public void Define(string macro, params string[] sources)
	{
		var files = new SortedSet<string>(StringComparer.Ordinal);
		foreach (string entry in shared.Concat(sources))
		{
			string path = Path.GetFullPath(entry, owner.ModuleDirectory);
			if (Directory.Exists(path))
			{
				foreach (string file in Directory.EnumerateFiles(path, "*", SearchOption.AllDirectories))
				{
					if (Path.GetExtension(file) is ".h" or ".hpp" or ".inl" or ".cpp" or ".c")
					{
						files.Add(Relative(file));
					}
				}
			}
			else
			{
				files.Add(Relative(path));
			}
		}
		using var buffer = new MemoryStream();
		using var writer = new BinaryWriter(buffer, Encoding.UTF8, true);
		writer.Write(macro);
		writer.Write(configuration);
		foreach (string file in files)
		{
			if (!digests.TryGetValue(file, out var digest))
			{
				string path = Path.GetFullPath(file, owner.ModuleDirectory);
				string text = File.ReadAllText(path).ReplaceLineEndings("\n");
				digest = SHA256.HashData(Encoding.UTF8.GetBytes(text));
				digests.Add(file, digest);
				// Editing the implementation must also invalidate a cached
				// UBT makefile, even if no module rule was edited.
				owner.ExternalDependencies.Add(path);
			}
			writer.Write(file);
			writer.Write(digest);
		}
		writer.Flush();
		string id = Convert.ToHexString(SHA256.HashData(buffer.ToArray())).ToLowerInvariant();
		owner.PrivateDefinitions.Add($"{macro}=\"{id}\"");
	}

	string Relative(string path) => Path.GetRelativePath(owner.ModuleDirectory, path).Replace('\\', '/');
}
