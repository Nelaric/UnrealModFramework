// Copyright (c) 2026 Nelaric Contributors
using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Runtime.InteropServices;

namespace Mod.UHT;

/// <summary>Resolves host-specific tool paths and arguments for UHT.</summary>
internal static class ToolPlatform
{
	internal static StringComparison PathComparison =>
		OperatingSystem.IsWindows() ? StringComparison.OrdinalIgnoreCase : StringComparison.Ordinal;

	internal static StringComparer PathComparer =>
		OperatingSystem.IsWindows() ? StringComparer.OrdinalIgnoreCase : StringComparer.Ordinal;

	internal static string ArchitectureName => RuntimeInformation.ProcessArchitecture == Architecture.Arm64 ? "arm64" : "x64";

	internal static string HostPlatform =>
		OperatingSystem.IsWindows() ? "Win64"
		: OperatingSystem.IsMacOS() ? "Mac"
		: ArchitectureName == "arm64" ? "LinuxArm64"
		: "Linux";

	// Receipt identity uses toolchain platform names. HostPlatform uses UBT names.
	internal static string ReceiptPlatform =>
		OperatingSystem.IsWindows() ? "Windows" : OperatingSystem.IsMacOS() ? "Darwin" : "Linux";

	internal static string EditorProgram =>
		OperatingSystem.IsWindows() ? "UnrealEditor-Cmd.exe"
		: OperatingSystem.IsMacOS() ? "UnrealEditor.app/Contents/MacOS/UnrealEditor"
		: "UnrealEditor";

	internal static string[] EditorMetadataArguments =>
		OperatingSystem.IsMacOS() ? new[] { "-skipminspeccheck", "-buildmachine", "-notracethreading" } : Array.Empty<string>();

	internal static string Launcher(string assembly) => Path.ChangeExtension(assembly, OperatingSystem.IsWindows() ? ".exe" : null);

	internal static IEnumerable<string> LibClangCandidates()
	{
		if (OperatingSystem.IsWindows())
		{
			return new[] { Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.ProgramFiles), "LLVM", "bin", "libclang.dll") };
		}
		if (OperatingSystem.IsMacOS())
		{
			return new[]
			{
				"/opt/homebrew/opt/llvm/lib/libclang.dylib",
				"/usr/local/opt/llvm/lib/libclang.dylib",
				"/Applications/Xcode.app/Contents/Developer/Toolchains/XcodeDefault.xctoolchain/usr/lib/libclang.dylib",
			};
		}
		return Directory.Exists("/usr/lib")
			? Directory.EnumerateDirectories("/usr/lib", "llvm-*")
				.OrderByDescending(path => int.TryParse(Path.GetFileName(path)[5..], out int major) ? major : 0)
				.SelectMany(path => new[] { Path.Combine(path, "lib/libclang.so.1"), Path.Combine(path, "lib/libclang.so") })
			: Array.Empty<string>();
	}

	internal static string ExecutableName(string name) => OperatingSystem.IsWindows() ? name + ".exe" : name;

	internal static string LocalExecutable(string plugin, string tool) =>
		Path.Combine(plugin, "Tools", "build", tool, ExecutableName(tool));

	internal static bool IsModTool(string executable) =>
		string.Equals(Path.GetFileName(executable), ExecutableName("ModTool"), PathComparison);

	/// <summary>Adds the group selector when invoking the unified ModTool entry point.</summary>
	/// <returns>Arguments in the selected executable's expected order.</returns>
	internal static string[] Arguments(string executable, string group, params string[] arguments)
	{
		if (!IsModTool(executable))
		{
			return arguments;
		}
		var result = new string[arguments.Length + 1];
		result[0] = group;
		Array.Copy(arguments, 0, result, 1, arguments.Length);
		return result;
	}
}
