// Copyright (c) 2026 Nelaric Contributors
using System;
using System.IO;
using System.Linq;
using UnrealBuildTool;

// Wasmtime is a game build dependency. Never search installed Mods or the
// working directory for an engine, nor stage a library supplied by a Mod.
public class ModWASM : ModuleRules
{
	private const string WasmtimeVersion = "48.0.11";

	public ModWASM(ReadOnlyTargetRules Target)
		: base(Target)
	{
		ModEnv.RegisterAuthoring(this, "Wasm", "Authoring", "Mod::Editor::FWasmAuthoring");
		PCHUsage = PCHUsageMode.UseExplicitOrSharedPCHs;
		PrivateDependencyModuleNames.AddRange(new[] { "Core", "ModEnv", "Json" });
		string mode = Environment.GetEnvironmentVariable("UMF_WITH_WASMTIME");
		if (mode is not (null or "" or "0" or "1"))
		{
			throw new BuildException("UMF_WITH_WASMTIME must be 0, 1 or unset.");
		}
		if (mode == "0")
		{
			PrivateDefinitions.Add("UMF_WITH_WASMTIME=0");
			return;
		}

		bool windows = Target.Platform == UnrealTargetPlatform.Win64;
		bool linux = Target.Platform == UnrealTargetPlatform.Linux;
		bool mac = Target.Platform == UnrealTargetPlatform.Mac;
		bool android = Target.Platform == UnrealTargetPlatform.Android;
		bool ios = Target.Platform == UnrealTargetPlatform.IOS;
		string architecture = Target.Architectures.ToString();
		bool supported =
			((windows || linux) && architecture == "x64")
			|| ((android || ios) && architecture == "arm64")
			|| (mac && architecture is "x64" or "arm64");
		if (!supported)
		{
			throw new BuildException(
				$"ModWASM has no Wasmtime target for {Target.Platform}/{architecture}. "
					+ "Choose one supported game platform and architecture."
			);
		}

		string platform =
			windows ? "Windows"
			: linux ? "Linux"
			: mac ? "Darwin"
			: android ? "Android"
			: "IOS";
		AddWasmtimePackage($"{platform}-{architecture}", Environment.GetEnvironmentVariable("WASMTIME_ROOT"));
		PrivateDefinitions.Add("UMF_WITH_WASMTIME=1");
		if (windows)
		{
			PublicSystemLibraries.AddRange(
				new[]
				{
					"ws2_32.lib",
					"advapi32.lib",
					"userenv.lib",
					"ntdll.lib",
					"shell32.lib",
					"ole32.lib",
					"bcrypt.lib",
				}
			);
		}
		else if (linux)
		{
			PublicSystemLibraries.AddRange(new[] { "dl", "pthread", "m", "rt" });
		}
		else if (android)
		{
			// Bionic supplies pthread and rt. UBT aligns the final ELF segments to 16 KiB at link time.
			PublicSystemLibraries.AddRange(new[] { "android", "log", "dl", "m", "atomic" });
			AddAndroidUnwinder(Target);
		}
		else if (mac || ios)
		{
			PublicFrameworks.AddRange(new[] { "Security", "CoreFoundation" });
		}
	}

	// AndroidToolChain converts archive paths to -L and -l. UE Core already supplies a different
	// libunwind.a, so keep LLVM's frame registration functions addressable under a distinct name.
	private void AddAndroidUnwinder(ReadOnlyTargetRules target)
	{
		string ndk = Environment.GetEnvironmentVariable("NDKROOT")?.Trim('"');
		if (string.IsNullOrEmpty(ndk))
		{
			throw new BuildException("ModWASM requires the Android NDK selected by UnrealBuildTool (NDKROOT).");
		}
		string host =
			OperatingSystem.IsWindows() ? "windows-x86_64"
			: OperatingSystem.IsMacOS() ? "darwin-x86_64"
			: "linux-x86_64";
		string toolchain = Path.Combine(ndk, "toolchains", "llvm", "prebuilt", host);
		string clang = Path.Combine(toolchain, "lib", "clang");
		string[] archives = Directory
			.EnumerateDirectories(clang)
			.Select(version => Path.Combine(version, "lib", "linux", "aarch64", "libunwind.a"))
			.Where(File.Exists)
			.ToArray();
		if (archives.Length != 1)
		{
			throw new BuildException($"Expected one Android ARM64 libunwind.a under {clang}, found {archives.Length}.");
		}

		string objcopy = Path.Combine(
			toolchain,
			"bin",
			OperatingSystem.IsWindows() ? "llvm-objcopy.exe" : "llvm-objcopy"
		);
		if (!File.Exists(objcopy))
		{
			throw new BuildException($"Missing Android NDK tool: {objcopy}");
		}
		string source = archives[0];
		ExternalDependencies.Add(source);
		ExternalDependencies.Add(objcopy);
		string root = target.ProjectFile?.Directory.FullName ?? PluginDirectory;
		string directory = Path.Combine(root, "Intermediate", "ModTools", "ModWASM", "Android", "arm64-v8a");
		string digest = Convert.ToHexString(System.Security.Cryptography.SHA256.HashData(File.ReadAllBytes(source)));
		string library = Path.Combine(directory, $"libumf_ndk_frames_{digest[..16]}.a");
		if (!File.Exists(library) || new FileInfo(library).Length == 0)
		{
			Directory.CreateDirectory(directory);
			string temporary = library + "." + Guid.NewGuid().ToString("N");
			// The same LLVM object defines the frame hooks and _Unwind_* routines already owned by
			// UE's libunwindbacktrace. Keep __register_frame and __deregister_frame externally visible.
			var start = new System.Diagnostics.ProcessStartInfo(objcopy)
			{
				UseShellExecute = false,
				CreateNoWindow = true,
				ArgumentList = { "--wildcard", "--localize-symbol=_Unwind_*", source, temporary },
			};
			try
			{
				using var process =
					System.Diagnostics.Process.Start(start) ?? throw new BuildException($"Cannot start {objcopy}");
				process.WaitForExit();
				if (process.ExitCode != 0)
				{
					throw new BuildException(
						$"Could not isolate Android frame registration in {source} (exit {process.ExitCode})."
					);
				}
				File.Move(temporary, library, overwrite: true);
			}
			finally
			{
				File.Delete(temporary);
			}
		}
		PublicAdditionalLibraries.Add(library);
	}

	// Validate an override against the same C API contract as a prepared package.
	private void AddWasmtimePackage(string target, string root)
	{
		string directory = Path.Combine(PluginDirectory, "ThirdParty", "Wasmtime");
		string setup = Path.Combine(directory, "Setup.cmake");
		string remedy =
			$"Point WASMTIME_ROOT to an absolute path containing the {target} Wasmtime {WasmtimeVersion} C API.";
		if (string.IsNullOrEmpty(root))
		{
			string manifest = Path.Combine(directory, "Packages.txt");
			if (!File.Exists(manifest))
			{
				throw new BuildException($"ModWASM is missing {manifest}. {remedy}");
			}
			ExternalDependencies.Add(manifest);
			string[] package = File.ReadLines(manifest)
				.FirstOrDefault(line => line.StartsWith(target + " ", StringComparison.Ordinal))
				?.Split(' ');
			if (package == null || package.Length != 4)
			{
				throw new BuildException($"ModWASM has no package for {target} in {manifest}. {remedy}");
			}
			root = Path.GetFullPath(Path.Combine(directory, package[1]));
			remedy =
				$"Run cmake -DWASMTIME_TARGET={target} -P \"{setup}\" or set WASMTIME_ROOT. "
				+ "Set UMF_WITH_WASMTIME=0 only for a build without WASM execution.";
			string receipt = Path.Combine(root, ".sha256");
			if (!File.Exists(receipt) || File.ReadLines(receipt).FirstOrDefault() != package[2])
			{
				throw new BuildException($"ModWASM requires the pinned {target} Wasmtime C API in {root}. {remedy}");
			}
			ExternalDependencies.Add(receipt);
		}
		else if (!Path.IsPathFullyQualified(root))
		{
			throw new BuildException($"ModWASM received a relative WASMTIME_ROOT '{root}'. {remedy}");
		}

		string include = Path.Combine(root, "include");
		string header = Path.Combine(include, "wasmtime.h");
		string config = Path.Combine(include, "wasmtime", "conf.h");
		string library = Path.Combine(
			root,
			"lib",
			Target.Platform == UnrealTargetPlatform.Win64 ? "wasmtime.lib" : "libwasmtime.a"
		);
		foreach (
			string file in new[]
			{
				Path.Combine(include, "wasm.h"),
				Path.Combine(include, "wasi.h"),
				header,
				Path.Combine(include, "wasmtime", "config.h"),
				config,
				library,
			}
		)
		{
			if (!File.Exists(file) || new FileInfo(file).Length == 0)
			{
				throw new BuildException($"ModWASM requires a nonempty {file}. {remedy}");
			}
			ExternalDependencies.Add(file);
		}
		if (!File.ReadLines(header).Contains($"#define WASMTIME_VERSION \"{WasmtimeVersion}\""))
		{
			throw new BuildException($"ModWASM requires Wasmtime {WasmtimeVersion} in {header}. {remedy}");
		}
		var features = File.ReadLines(config).Select(line => line.Trim()).ToHashSet(StringComparer.Ordinal);
		foreach (string feature in new[] { "WASMTIME_FEATURE_CRANELIFT", "WASMTIME_FEATURE_PULLEY" })
		{
			if (!features.Contains($"#define {feature}") && !features.Contains($"#define {feature} 1"))
			{
				throw new BuildException($"ModWASM requires {feature} in {config} to compile Wasm to Pulley. {remedy}");
			}
		}
		using var archive = new BinaryReader(File.OpenRead(library));
		if (new string(archive.ReadChars(8)) != "!<arch>\n")
		{
			throw new BuildException($"ModWASM requires a static Wasmtime archive for {target} at {library}. {remedy}");
		}

		PrivateIncludePaths.Add(include);
		PublicAdditionalLibraries.Add(library);
	}
}
