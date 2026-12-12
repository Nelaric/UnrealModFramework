// Copyright (c) 2026 Nelaric Contributors
using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using UnrealBuildBase;

namespace Mod.UHT;

/// <summary>Protects existing project Editor products while another target exports metadata.</summary>
/// <remarks>UBT uses the same module names for bootstrap and linked Editors. The outer Game build
/// does not relink Editor modules. Keep each previous product beside its destination so restoring
/// it is atomic even when additional project plugins reside on another volume.</remarks>
internal sealed class EditorBuildProducts : IDisposable
{
	private const string BackupExtension = ".umf-editor-backup";
	private readonly string journal;
	private string suffix = "";
	private readonly string project;
	private readonly NativeBuildMetadata.Target editor;
	private readonly List<string> saved = new();

	internal EditorBuildProducts(string project, NativeBuildMetadata.Target editor)
	{
		this.project = project;
		this.editor = editor;
		journal = Path.Combine(
			Path.GetDirectoryName(project)!,
			"Intermediate",
			"ModTools",
			"EditorState",
			editor.name,
			editor.platform,
			editor.configuration,
			".bootstrap-owner"
		);
	}

	private IEnumerable<string> Products(bool recover)
	{
		var options = new EnumerationOptions
		{
			RecurseSubdirectories = true,
			AttributesToSkip = FileAttributes.ReparsePoint,
			IgnoreInaccessible = false,
		};
		string pattern = recover ? "*" + suffix : "*";
		foreach (var root in InstalledBuildInputs.ProjectRoots(project))
		{
			string directory = Path.Combine(root.FullName, "Binaries", editor.platform);
			if (!Directory.Exists(directory))
			{
				continue;
			}
			if ((File.GetAttributes(directory) & FileAttributes.ReparsePoint) != 0)
			{
				throw new IOException($"Cannot protect linked Editor output directory {directory}.");
			}
			foreach (string path in Directory.EnumerateFiles(directory, pattern, options))
			{
				string product = recover ? path[..^suffix.Length] : path;
				string name = Path.GetFileNameWithoutExtension(product);
				bool module =
					name == "UnrealEditor"
					|| name.StartsWith("UnrealEditor-", StringComparison.Ordinal)
					|| name.StartsWith("libUnrealEditor-", StringComparison.Ordinal);
				if (module && Path.GetExtension(product) is ".dll" or ".so" or ".dylib" or ".modules" or ".pdb")
				{
					yield return product;
				}
				else if (
					Path.GetExtension(product) == ".target"
					&& (
						name == editor.name
						|| name.StartsWith($"{editor.name}-{editor.platform}-Development", StringComparison.Ordinal)
					)
				)
				{
					yield return product;
				}
			}
		}

		string state = Path.Combine(
			Path.GetDirectoryName(project)!,
			"Intermediate",
			"ModTools",
			"EditorState",
			editor.name,
			editor.platform,
			editor.configuration
		);
		foreach (string name in new[] { "inputs.json", editor.architecture + ".json" })
		{
			string product = Path.Combine(state, name);
			if (File.Exists(recover ? product + suffix : product))
			{
				yield return product;
			}
		}
	}

	// A forced process termination can skip Dispose. No paths from a recovery
	// manifest are accepted. Only known Editor outputs can be restored.
	internal void Recover()
	{
		// Never treat a file as ours based on a predictable extension alone.
		if (!File.Exists(journal))
		{
			return;
		}
		if (
			(File.GetAttributes(journal) & FileAttributes.ReparsePoint) != 0
			|| new FileInfo(journal).Length != 32
			|| !Guid.TryParseExact(File.ReadAllText(journal), "N", out Guid transaction)
		)
		{
			throw new IOException("Invalid Editor bootstrap recovery record.");
		}
		suffix = "." + transaction.ToString("N") + BackupExtension;
		saved.AddRange(Products(recover: true).Distinct(ToolPlatform.PathComparer));
		Dispose();
	}

	internal EditorBuildProducts Preserve()
	{
		Directory.CreateDirectory(Path.GetDirectoryName(journal)!);
		string transaction = Guid.NewGuid().ToString("N");
		suffix = "." + transaction + BackupExtension;
		string pendingJournal = journal + "." + transaction;
		try
		{
			File.WriteAllText(pendingJournal, transaction);
			File.Move(pendingJournal, journal);
		}
		finally
		{
			File.Delete(pendingJournal);
		}
		try
		{
			foreach (string product in Products(recover: false).Distinct(ToolPlatform.PathComparer).ToArray())
			{
				// Publish a backup only after all its bytes have reached the destination.
				string pending = product + "." + Guid.NewGuid().ToString("N") + ".tmp";
				try
				{
					File.Copy(product, pending);
					File.Move(pending, product + suffix);
					saved.Add(product);
				}
				finally
				{
					File.Delete(pending);
				}
			}
			return this;
		}
		catch
		{
			Dispose();
			throw;
		}
	}

	public void Dispose()
	{
		List<Exception>? errors = null;
		foreach (string product in saved)
		{
			try
			{
				string backup = product + suffix;
				var original = new FileInfo(backup);
				var current = new FileInfo(product);
				if ((original.Attributes & FileAttributes.ReparsePoint) != 0)
				{
					throw new IOException($"Cannot restore linked Editor product {backup}.");
				}
				if (
					current.Exists
					&& current.Length == original.Length
					&& current.LastWriteTimeUtc == original.LastWriteTimeUtc
				)
				{
					File.Delete(backup);
					continue;
				}
				File.Move(backup, product, overwrite: true);
				FileItem.ResetCachedInfo(product);
			}
			catch (Exception error) when (error is IOException or UnauthorizedAccessException)
			{
				(errors ??= new()).Add(error);
			}
		}
		saved.Clear();
		if (errors != null)
		{
			throw new AggregateException("Could not restore the Editor products after metadata export.", errors);
		}
		File.Delete(journal);
	}
}
