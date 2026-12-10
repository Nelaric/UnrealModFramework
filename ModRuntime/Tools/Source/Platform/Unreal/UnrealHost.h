// Copyright (c) 2026 Nelaric Contributors
/** @file UnrealHost.h */
#pragma once

namespace Mod::Tools::UnrealHost
{
#if defined(_WIN32)
inline constexpr char Platform[] = "Win64";
inline constexpr char ReceiptPlatform[] = "Windows";
inline constexpr char EditorProgram[] = "UnrealEditor-Cmd.exe";
inline constexpr char BuildMachineKey[] = "ISBUILDMACHINE";
#elif defined(__APPLE__)
inline constexpr char Platform[] = "Mac";
inline constexpr char ReceiptPlatform[] = "Darwin";
inline constexpr char EditorProgram[] = "UnrealEditor.app/Contents/MacOS/UnrealEditor";
inline constexpr char BuildMachineKey[] = "IsBuildMachine";
#else
#if defined(__aarch64__)
inline constexpr char Platform[] = "LinuxArm64";
#else
inline constexpr char Platform[] = "Linux";
#endif
inline constexpr char ReceiptPlatform[] = "Linux";
inline constexpr char EditorProgram[] = "UnrealEditor";
inline constexpr char BuildMachineKey[] = "IsBuildMachine";
#endif

#if defined(_M_ARM64) || defined(__aarch64__)
inline constexpr char Architecture[] = "arm64";
#else
inline constexpr char Architecture[] = "x64";
#endif
} // namespace Mod::Tools::UnrealHost
