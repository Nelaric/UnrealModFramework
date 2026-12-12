// Copyright (c) 2026 Nelaric Contributors
using System;
using System.IO;
using System.Runtime.InteropServices;

namespace Mod.UHT;

/// <summary>Resolves host-specific tool paths and arguments for UHT.</summary>
internal static class ToolPlatform
{
	internal static StringComparison PathComparison =>
		OperatingSystem.IsWindows() ? StringComparison.OrdinalIgnoreCase : StringComparison.Ordinal;

	internal static StringComparer PathComparer =>
		OperatingSystem.IsWindows() ? StringComparer.OrdinalIgnoreCase : StringComparer.Ordinal;

	internal static string ArchitectureName =>
		RuntimeInformation.ProcessArchitecture == Architecture.Arm64 ? "arm64" : "x64";

	internal static string HostPlatform =>
		OperatingSystem.IsWindows() ? "Win64"
		: OperatingSystem.IsMacOS() ? "Mac"
		: ArchitectureName == "arm64" ? "LinuxArm64"
		: "Linux";

	internal static string EditorProgram =>
		OperatingSystem.IsWindows() ? "UnrealEditor-Cmd.exe"
		: OperatingSystem.IsMacOS() ? "UnrealEditor.app/Contents/MacOS/UnrealEditor"
		: "UnrealEditor";

	internal static string[] EditorMetadataArguments =>
		OperatingSystem.IsMacOS()
			? new[] { "-skipminspeccheck", "-buildmachine", "-notracethreading" }
			: Array.Empty<string>();

	internal static string Launcher(string assembly) =>
		Path.ChangeExtension(assembly, OperatingSystem.IsWindows() ? ".exe" : null);

	internal static string BundledLibClang(string plugin)
	{
		string root = Path.Combine(plugin, "Tools", "ThirdParty", "libclang");
		if (OperatingSystem.IsWindows() && RuntimeInformation.ProcessArchitecture == Architecture.X64)
		{
			return Path.Combine(root, "bin", "libclang.dll");
		}
		if (OperatingSystem.IsLinux() && RuntimeInformation.ProcessArchitecture == Architecture.X64)
		{
			return Path.Combine(root, "lib", "libclang.so");
		}
		if (OperatingSystem.IsMacOS())
		{
			return Path.Combine(root, "lib", $"libclang-{ArchitectureName}.dylib");
		}
		throw new PlatformNotSupportedException("No bundled libclang for this host. Set UMF_MHT_LIBCLANG.");
	}

	internal static string ExecutableName(string name) => OperatingSystem.IsWindows() ? name + ".exe" : name;

	internal static string LocalExecutable(string plugin) =>
		Path.Combine(plugin, "Tools", "build", "ModTool", ExecutableName("ModTool"));
}
