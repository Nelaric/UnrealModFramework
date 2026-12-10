// Copyright (c) 2026 Nelaric Contributors
/** @file UnrealHost.h
 * @brief Resolves the host paths required to invoke Unreal tools.
 * @details Part of ModTool's platform adapters.
 */
#pragma once

/// Locates host tools and target layout for Unreal builds.
namespace Mod::Tools::UnrealHost
{
#if defined(_WIN32)
/// UBT platform name for a Windows host build.
inline constexpr char Platform[] = "Win64";
/// Platform directory used for Windows target receipts.
inline constexpr char ReceiptPlatform[] = "Windows";
/// Editor executable used for unattended commands on Windows.
inline constexpr char EditorProgram[] = "UnrealEditor-Cmd.exe";
/// Windows environment key that marks a build machine.
inline constexpr char BuildMachineKey[] = "ISBUILDMACHINE";
#elif defined(__APPLE__)
/// UBT platform name for a macOS host build.
inline constexpr char Platform[] = "Mac";
/// Platform directory used for macOS target receipts.
inline constexpr char ReceiptPlatform[] = "Darwin";
/// Editor executable path relative to the macOS binaries directory.
inline constexpr char EditorProgram[] = "UnrealEditor.app/Contents/MacOS/UnrealEditor";
/// Environment key that marks a macOS build machine.
inline constexpr char BuildMachineKey[] = "IsBuildMachine";
#else
#if defined(__aarch64__)
/// UBT platform name for a Linux ARM64 host build.
inline constexpr char Platform[] = "LinuxArm64";
#else
/// UBT platform name for a Linux x64 host build.
inline constexpr char Platform[] = "Linux";
#endif
/// Platform directory used for Linux target receipts.
inline constexpr char ReceiptPlatform[] = "Linux";
/// Editor executable used for unattended commands on Linux.
inline constexpr char EditorProgram[] = "UnrealEditor";
/// Environment key that marks a Linux build machine.
inline constexpr char BuildMachineKey[] = "IsBuildMachine";
#endif

#if defined(_M_ARM64) || defined(__aarch64__)
/// Architecture key used for the ARM64 host's tool and SDK paths.
inline constexpr char Architecture[] = "arm64";
#else
/// Architecture key used for the x64 host's tool and SDK paths.
inline constexpr char Architecture[] = "x64";
#endif
} // namespace Mod::Tools::UnrealHost
