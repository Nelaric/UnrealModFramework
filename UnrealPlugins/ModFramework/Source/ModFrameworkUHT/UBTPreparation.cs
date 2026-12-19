// Copyright (c) 2026 Nelaric Contributors
using System;
using System.Collections;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.Linq;
using System.Text;
using System.Text.Json;
using System.Text.Json.Nodes;
using System.Text.RegularExpressions;
using EpicGames.Core;
using EpicGames.UHT.Utils;
using Microsoft.Extensions.Logging;
using UnrealBuildBase;
using JsonObject = System.Text.Json.Nodes.JsonObject;

namespace Mod.UHT;

/// <summary>Prepares native generation inputs before UBT creates the regular compile actions.</summary>
internal static class UBTPreparation
{
	private static readonly JsonSerializerOptions JsonOptions = new() { WriteIndented = true };

	internal sealed record ExportModule(string Name, string Rules, bool CppExports);

	internal static string ArchitectureName(string name) =>
		name switch
		{
			"aarch64" or "arm64-v8a" or "ARM64" => "arm64",
			"x86_64" or "amd64" or "X64" => "x64",
			_ => name,
		};

	/// <summary>Captures compiler inputs and writes the resolved UHT build input.</summary>
	/// <param name="logger">Receives UBT collection diagnostics.</param>
	/// <param name="engine">Engine directory used for the target build.</param>
	/// <param name="project">Project descriptor for the selected target.</param>
	/// <param name="variantDirectory">Destination for the input and compiler snapshot.</param>
	/// <param name="variant">Target, platform, configuration, and CPU architecture.</param>
	/// <param name="modules">Modules eligible to contribute exported declarations.</param>
	/// <param name="blueprintBinding">Optional module for generated Blueprint bindings.</param>
	/// <param name="reflection">Reflected identities gathered by the current UHT session.</param>
	/// <param name="sources">Optional authored-path mapping for UBT source copies.</param>
	/// <param name="clang">Path of the analysis library selected for the host.</param>
	/// <param name="timeout">Seconds allowed for a UBT analysis invocation.</param>
	/// <returns>Path to the JSON document consumed by the declaration tool.</returns>
	internal static string PrepareInput(
		ILogger logger,
		string engine,
		string project,
		string variantDirectory,
		(string Target, string Platform, string Configuration, string Architecture) variant,
		IReadOnlyList<ExportModule> modules,
		(string Name, string Directory)? blueprintBinding,
		object reflection,
		StockSourceLayout? sources,
		string clang,
		int timeout
	)
	{
		if (!File.Exists(clang))
		{
			throw new UhtException($"ModFramework MHT: missing libclang at \"{clang}\".");
		}
		string llvmRoot = Path.GetFullPath("..", Path.GetDirectoryName(clang)!);
		string resources =
			Environment.GetEnvironmentVariable("UMF_MHT_CLANG_RESOURCE_DIR")
			?? Path.Combine(llvmRoot, "lib", "clang", "21");
		if (!File.Exists(Path.Combine(resources, "include", "stddef.h")))
		{
			throw new UhtException("ModFramework MHT: invalid Clang resource directory: " + resources);
		}
		var owners = modules.ToDictionary(
			module => Path.GetDirectoryName(Path.GetFullPath(module.Rules))!,
			module => module.Name,
			ToolPlatform.PathComparer
		);
		string database = Path.Combine(variantDirectory, "UBT", "compile_commands.json");
		using JsonDocument descriptor = JsonDocument.Parse(
			File.ReadAllText(Path.Combine(variantDirectory, "Target.json"))
		);
		JsonElement toolchain = descriptor.RootElement.GetProperty("toolchain");
		bool windowsTarget = variant.Platform == "Win64";
		JsonObject roots = new();
		var units = new SortedDictionary<string, List<string>>(StringComparer.Ordinal);
		if (owners.Count > 0)
		{
			logger.LogInformation(
				"ModFramework MHT: discovering compile actions for {Target}/{Configuration}.",
				variant.Target,
				variant.Configuration
			);
			var arguments = TargetArguments("-Mode=GenerateClangDatabase", variant, toolchain);
			// This scan produces the bindings that the outer target will compile against.
			arguments.Add("-UmfDeferLinkedBindings");
			arguments.Add("-NoPCH");
			arguments.Add("-NoSharedPCH");
			if (Environment.GetEnvironmentVariable("UMF_SDK_CONTRACT_ROOT") != null)
			{
				arguments.Add("-NoExecCodeGenActions");
			}
			// COMPAT: Installed UBT writes analysis actions into the regular
			// target's intermediate directory. Restore cached response files
			// before the outer makefile resumes after UHT.
			using var liveInputs = Unreal.IsEngineInstalled()
				? new InstalledBuildInputs(
					project,
					variant.Platform,
					variant.Target,
					descriptor.RootElement.GetProperty("target").GetProperty("type").GetString()!,
					variant.Configuration
				)
				: null;
			Run(
				logger,
				engine,
				project,
				arguments,
				timeout,
				"ModFramework MHT compile database",
				path =>
					CaptureDatabase(
						path,
						database,
						owners,
						units,
						liveInputs != null,
						sources,
						variant.Platform,
						variant.Architecture,
						roots
					),
				stock: sources != null
			);
		}
		else
		{
			ModFrameworkExporter.WriteFileIfChanged(database, "[]"u8.ToArray());
		}
		var modulesByName = modules.ToDictionary(module => module.Name, StringComparer.Ordinal);
		JsonObject input = new();
		input["targetType"] = descriptor.RootElement.GetProperty("target").GetProperty("type").GetString();
		input["reflection"] = JsonSerializer.SerializeToNode(reflection);
		input["stockSourceCopies"] = sources != null;
		if (blueprintBinding is { } binding)
		{
			input["blueprintBindingModule"] = JsonSerializer.SerializeToNode(
				new { name = binding.Name, sourceDirectory = binding.Directory }
			);
		}
		input["modules"] = JsonSerializer.SerializeToNode(
			units.Select(pair => new
			{
				name = pair.Key,
				sourceDirectory = Path.GetDirectoryName(modulesByName[pair.Key].Rules),
				cppExports = modulesByName[pair.Key].CppExports,
				translationUnits = pair.Value.OrderBy(path => path, StringComparer.Ordinal),
			})
		);
		input["schemaVersion"] = 0;
		input["objectReturnPolicy"] = "ErrorIfNull";
		input["project"] = project;
		input["target"] = variant.Target;
		input["platform"] = variant.Platform;
		input["configuration"] = variant.Configuration;
		input["architecture"] = variant.Architecture;
		input["compilationDatabase"] = database;
		// libclang only needs a type-correct AST for UE's compiler-specific constexpr declarations.
		JsonArray analysis = new("-resource-dir=" + resources, "-Wno-invalid-constexpr");
		logger.LogInformation(
			"ModFramework: suppress invalid-constexpr in libclang analysis of UE headers compiled by the target toolchain."
		);
		if (windowsTarget)
		{
			if (units.Count != 0 && CompilerCompatibility(database, units.First().Value[0]) is string compatibility)
			{
				analysis.Insert(1, "-fms-compatibility-version=" + compatibility);
				if (variant.Architecture == "arm64")
				{
					analysis.Add("-include");
					analysis.Add(PrepareMsvcArm64NeonHeader(variantDirectory));
				}
			}
			analysis.Add(
				"--target="
					+ (
						variant.Architecture switch
						{
							"arm64" => "aarch64",
							"x64" => "x86_64",
							_ => variant.Architecture,
						}
					)
					+ "-pc-windows-msvc"
			);
		}
		else if (variant.Platform is "Mac" or "IOS")
		{
			// UBT uses prebuilt AppleClang header modules. Libclang analyzes the SDK headers as text.
			analysis.Add("-fno-modules");
			analysis.Add("-fno-implicit-module-maps");
			// Standalone libclang defines TARGET_OS_UEFI for Darwin, but the native AppleClang build does not.
			analysis.Add("-UTARGET_OS_UEFI");
		}
		input["analysisArguments"] = analysis;
		roots["Engine"] = engine;
		roots["LlvmResource"] = llvmRoot;
		if (windowsTarget)
		{
			roots["MSVC"] = toolchain.GetProperty("msvcDirectory").GetString();
			roots["WindowsSDK"] = toolchain.GetProperty("windowsSdkDirectory").GetString();
		}
		input["pathRoots"] = roots;
		string path = Path.Combine(variantDirectory, "BuildInput.json");
		ModFrameworkExporter.WriteFileIfChanged(path, JsonSerializer.SerializeToUtf8Bytes(input, JsonOptions));
		return path;
	}

	private static List<string> TargetArguments(
		string mode,
		(string Target, string Platform, string Configuration, string Architecture) variant,
		JsonElement toolchain
	)
	{
		List<string> arguments = new()
		{
			mode,
			variant.Target,
			variant.Platform,
			variant.Configuration,
			$"-Architecture={variant.Architecture}",
		};
		if (variant.Platform == "Win64")
		{
			arguments.Add($"-Compiler={toolchain.GetProperty("compiler").GetString()}");
			arguments.Add($"-CompilerVersion={toolchain.GetProperty("compilerVersion").GetString()}");
			arguments.Add($"-WindowsSDKVersion={toolchain.GetProperty("windowsSdkVersion").GetString()}");
		}
		return arguments;
	}

	internal static ExportModule[] ReadExportModules(
		ILogger logger,
		string engine,
		string project,
		JsonElement target,
		JsonElement toolchain,
		int timeout,
		bool stock,
		out SortedDictionary<string, object> authoring
	)
	{
		var args = TargetArguments(
			"-Mode=JsonExport",
			(
				target.GetProperty("name").GetString()!,
				target.GetProperty("platform").GetString()!,
				target.GetProperty("configuration").GetString()!,
				target.GetProperty("architecture").GetString()!
			),
			toolchain
		);
		JsonElement graph = default;
		Run(
			logger,
			engine,
			project,
			args,
			timeout,
			"ModFramework UBT module ownership",
			path =>
			{
				using JsonDocument document = JsonDocument.Parse(File.ReadAllText(path));
				graph = document.RootElement.Clone();
			},
			stock
		);
		var activeModules = graph
			.GetProperty("Binaries")
			.EnumerateArray()
			.SelectMany(binary => binary.GetProperty("Modules").EnumerateArray())
			.Select(module => module.GetString()!)
			.ToHashSet(StringComparer.OrdinalIgnoreCase);
		authoring = new(StringComparer.Ordinal);
		const string prefix = "UMF_AUTHORING_";
		foreach (var module in graph.GetProperty("Modules").EnumerateObject())
		{
			if (
				!activeModules.Contains(module.Name)
				|| !module.Value.TryGetProperty("PublicDefinitions", out var defines)
			)
			{
				continue;
			}
			foreach (var definition in defines.EnumerateArray())
			{
				string value = definition.GetString()!;
				if (
					!value.StartsWith(prefix, StringComparison.Ordinal)
					|| !value.EndsWith("=1", StringComparison.Ordinal)
				)
				{
					continue;
				}
				string[] fields = Encoding.UTF8.GetString(Convert.FromHexString(value[prefix.Length..^2])).Split('|');
				if (fields.Length != 3 || authoring.ContainsKey(fields[0]))
				{
					throw new UhtException($"Invalid or duplicate ModEnv authoring registration in {module.Name}.");
				}
				string rules = module.Value.GetProperty("Rules").GetString()!;
				string directory = Path.GetFullPath(Path.Combine(Path.GetDirectoryName(rules)!, fields[1]));
				authoring.Add(fields[0], new { directory, adapter = fields[2] });
			}
		}
		return graph
			.GetProperty("Modules")
			.EnumerateObject()
			.Where(module =>
				activeModules.Contains(module.Name) && module.Value.GetProperty("Type").GetString() == "CPlusPlus"
			)
			.Select(module => new ExportModule(
				module.Name,
				module.Value.GetProperty("Rules").GetString()!,
				module.Value.TryGetProperty("PublicDefinitions", out var definitions)
					&& definitions.EnumerateArray().Any(value => value.GetString() == "UMF_CPP_EXPORT_MODULE=1")
			))
			.Where(module => module.CppExports)
			.ToArray();
	}

	private static void Run(
		ILogger logger,
		string engine,
		string project,
		IReadOnlyList<string> targetArguments,
		int timeout,
		string description,
		Action<string>? readDatabase = null,
		bool stock = false
	)
	{
		DirectoryInfo work = Directory.CreateTempSubdirectory("umf-mht-");
		try
		{
			List<string> arguments = new(targetArguments);
			arguments.AddRange(
				new[]
				{
					$"-Project={project}",
					"-NoMutex",
					"-NoEngineChanges",
					"-NoHotReload",
					"-SkipRulesCompile",
					$"-Log={Path.Combine(work.FullName, "UBT.log")}",
				}
			);
			if (readDatabase != null)
			{
				arguments.Add(
					targetArguments.Contains("-Mode=JsonExport")
						? $"-OutputFile={Path.Combine(work.FullName, "target.json")}"
						: $"-OutputDir={work.FullName}"
				);
			}
			string output = Path.Combine(
				work.FullName,
				targetArguments.Contains("-Mode=JsonExport") ? "target.json" : "compile_commands.json"
			);
			if (NativeBuildAnalysis.TryRun(arguments.ToArray(), logger, stock))
			{
				readDatabase?.Invoke(output);
				return;
			}
			string ubt = Path.Combine(engine, "Binaries", "DotNET", "UnrealBuildTool", "UnrealBuildTool.dll");
			string launcher = ToolPlatform.Launcher(ubt);
			if (
				Environment.ProcessPath is string process
				&& Path.GetFileNameWithoutExtension(process).Equals("dotnet", StringComparison.OrdinalIgnoreCase)
			)
			{
				launcher = process;
				arguments.Insert(0, ubt);
			}
			Dictionary<string, string> environment = new(StringComparer.OrdinalIgnoreCase);
			foreach (DictionaryEntry entry in Environment.GetEnvironmentVariables())
			{
				environment[(string)entry.Key] = (string)entry.Value!;
			}
			environment["TEMP"] = work.FullName;
			environment["TMP"] = work.FullName;
			environment["TMPDIR"] = work.FullName;
			environment["UnrealBuildTool_TMP"] = work.FullName;
			environment["UseSharedCompilation"] = "false";
			environment["UMF_UBT_ANALYSIS"] = "1";
			MHTProcess.Run(
				logger,
				launcher,
				arguments,
				Path.GetDirectoryName(project)!,
				timeout,
				description,
				environment: environment
			);
			readDatabase?.Invoke(output);
		}
		finally
		{
			work.Delete(recursive: true);
		}
	}

	private static void CaptureDatabase(
		string raw,
		string output,
		Dictionary<string, string> owners,
		SortedDictionary<string, List<string>> units,
		bool pinDefinitions,
		StockSourceLayout? sources,
		string platform,
		string architecture,
		JsonObject roots
	)
	{
		using JsonDocument database = JsonDocument.Parse(File.ReadAllText(raw));
		var entries = new List<object>();
		var captured = new HashSet<string>(ToolPlatform.PathComparer);
		foreach (JsonElement entry in database.RootElement.EnumerateArray())
		{
			string directory = entry.GetProperty("directory").GetString()!;
			string file = Path.GetFullPath(entry.GetProperty("file").GetString()!, directory);
			file = sources?.AuthoredPath(file, directory) ?? file;
			string ext = Path.GetExtension(file).ToLowerInvariant();
			if (ext is not (".cpp" or ".cc" or ".cxx"))
			{
				continue;
			}
			string? owner = null;
			for (string? parent = Path.GetDirectoryName(file); parent != null; parent = Path.GetDirectoryName(parent))
			{
				if (owners.TryGetValue(parent, out owner))
				{
					break;
				}
			}
			if (owner == null)
			{
				continue;
			}
			if (!captured.Add(file))
			{
				throw new UhtException($"ModFramework MHT: UBT produced multiple compile actions for \"{file}\".");
			}
			if (!units.TryGetValue(owner, out var ownerUnits))
			{
				units.Add(owner, ownerUnits = new());
			}
			ownerUnits.Add(file);
			string compilerCommand = entry.GetProperty("command").GetString()!;
			string[] compilerArgv = CommandLineArguments.Split(compilerCommand);
			string compilerExecutable = compilerArgv[0];
			List<string> arguments = new() { compilerExecutable };
			string compilerName = Path.GetFileNameWithoutExtension(compilerExecutable);
			bool usesGnuResponseSyntax = compilerName != "cl" && compilerName != "clang-cl";
			Expand(compilerArgv.Skip(1), directory, arguments, 0, usesGnuResponseSyntax);
			if (platform is "Android" or "IOS")
			{
				CaptureMobileToolchain(arguments, directory, platform, architecture, roots);
			}
			if (sources != null)
			{
				arguments = arguments.Select(sources.MapArgument).ToList();
				directory = sources.MapArgument(directory);
			}
			if (pinDefinitions)
			{
				InstalledBuildInputs.PinDefinitions(
					arguments,
					directory,
					Path.Combine(Path.GetDirectoryName(output)!, "Definitions", owner)
				);
			}
			entries.Add(
				new
				{
					file,
					directory,
					arguments,
				}
			);
		}
		ModFrameworkExporter.WriteFileIfChanged(output, JsonSerializer.SerializeToUtf8Bytes(entries, JsonOptions));
	}

	// Keep the NDK API level or iOS deployment target supplied by UBT. The
	// desktop libclang installation must not choose its own target or sysroot.
	private static void CaptureMobileToolchain(
		List<string> arguments,
		string directory,
		string platform,
		string architecture,
		JsonObject roots
	)
	{
		string? triple = null;
		string? sdk = null;
		for (int index = 1; index < arguments.Count; ++index)
		{
			string argument = arguments[index];
			if (argument.StartsWith("--target=", StringComparison.Ordinal))
			{
				triple = argument["--target=".Length..];
			}
			else if (argument is "-target" or "--target" && index + 1 < arguments.Count)
			{
				triple = arguments[++index];
			}
			else if (argument.StartsWith("--sysroot=", StringComparison.Ordinal))
			{
				sdk = argument["--sysroot=".Length..];
			}
			else if (argument is "-isysroot" or "--sysroot" && index + 1 < arguments.Count)
			{
				sdk = arguments[++index];
			}
		}
		bool matches =
			triple != null
			&& ArchitectureName(triple.Split('-')[0]) == architecture
			&& (
				platform == "Android"
					? Regex.IsMatch(triple, @"-linux-android[0-9]*\z")
					: Regex.IsMatch(triple, @"-apple-ios[0-9.]*\z") && architecture == "arm64"
			);
		if (!matches || string.IsNullOrEmpty(sdk))
		{
			throw new UhtException(
				$"ModFramework MHT: expected a {platform}/{architecture} device compile action with its SDK, got {triple}."
			);
		}
		string root = Path.GetFullPath(sdk, directory);
		if (roots["TargetSDK"] is { } previous && !ToolPlatform.PathComparer.Equals(previous.GetValue<string>(), root))
		{
			throw new UhtException("ModFramework MHT: inconsistent target SDK roots in UBT compile actions.");
		}
		roots["TargetSDK"] = root;
	}

	internal static List<string> SplitGnuResponse(string text)
	{
		List<string> tokens = new();
		StringBuilder token = new();
		char quote = '\0';
		for (int i = 0; i < text.Length; ++i)
		{
			char c = text[i];
			if (c == '\\' && i + 1 < text.Length)
			{
				token.Append(text[++i]);
			}
			else if (quote != '\0')
			{
				if (c == quote)
				{
					quote = '\0';
				}
				else
				{
					token.Append(c);
				}
			}
			else if (c == '"' || c == '\'')
			{
				quote = c;
			}
			else if (char.IsWhiteSpace(c))
			{
				if (token.Length > 0)
				{
					tokens.Add(token.ToString());
					token.Clear();
				}
				continue;
			}
			else
			{
				token.Append(c);
			}
		}
		if (quote != '\0')
		{
			throw new UhtException("Unterminated quote in compiler response file.");
		}
		if (token.Length > 0)
		{
			tokens.Add(token.ToString());
		}
		return tokens;
	}

	private static string PrepareMsvcArm64NeonHeader(string variantDirectory)
	{
		// Model MSVC's NEON implementation without hiding Clang from the standard library.
		string path = Path.Combine(variantDirectory, "MsvcArm64Neon.h");
		ModFrameworkExporter.WriteFileIfChanged(
			path,
			"""
			#pragma once
			#include "CoreTypes.h"
			#include "Math/Float16.h"
			#include <arm64_neon.h>
			#pragma push_macro("__clang__")
			#undef __clang__
			#include "Math/VectorRegister.h"
			#pragma pop_macro("__clang__")
			"""u8.ToArray()
		);
		return path;
	}

	private static string? CompilerCompatibility(string database, string source)
	{
		using JsonDocument commands = JsonDocument.Parse(File.ReadAllText(database));
		foreach (JsonElement entry in commands.RootElement.EnumerateArray())
		{
			if (
				!Path.GetFullPath(entry.GetProperty("file").GetString()!)
					.Equals(source, StringComparison.OrdinalIgnoreCase)
			)
			{
				continue;
			}
			string compiler = entry.GetProperty("arguments")[0].GetString()!;
			if (!Path.GetFileName(compiler).Equals("cl.exe", StringComparison.OrdinalIgnoreCase))
			{
				return null;
			}
			FileVersionInfo version = FileVersionInfo.GetVersionInfo(compiler);
			return $"{version.FileMajorPart}.{version.FileMinorPart}";
		}
		throw new UhtException($"ModFramework MHT: UBT did not produce a compile action for \"{source}\".");
	}

	internal static void Expand(
		IEnumerable<string> arguments,
		string directory,
		List<string> result,
		int depth,
		bool gnu = false
	)
	{
		if (depth > 16)
		{
			throw new UhtException("ModFramework MBT: response file nesting is too deep.");
		}
		foreach (string argument in arguments)
		{
			if (argument.StartsWith('@'))
			{
				string path = Path.GetFullPath(argument[1..].Trim('"'), directory);
				string contents;
				try
				{
					contents = File.ReadAllText(path);
				}
				catch (IOException exception) when (exception is FileNotFoundException or DirectoryNotFoundException)
				{
					throw new UhtException(
						$"ModFramework MBT: missing UBT response file \"{path}\". Refresh the supplied compilation database."
					);
				}
				Expand(
					gnu
						? UBTPreparation.SplitGnuResponse(contents)
						: CommandLineArguments.Split(contents.Replace('\r', ' ').Replace('\n', ' ')),
					directory,
					result,
					depth + 1,
					gnu
				);
			}
			else
			{
				result.Add(argument);
			}
		}
	}

	internal static string Identifier(JsonElement value, string key)
	{
		string name = value.GetProperty(key).GetString()!;
		if (!Regex.IsMatch(name, "\\A[A-Za-z_][A-Za-z0-9_]*\\z"))
		{
			throw new UhtException("ModFramework MBT: invalid producer identifier: " + name);
		}
		return name;
	}
}
