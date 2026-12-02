// Copyright (c) 2026 Nelaric Contributors
/** @file UnrealHost.h */
#pragma once

namespace Mod::Tools::UnrealHost
{
#if defined(_WIN32)
inline constexpr char Platform[] = "Win64";
#elif defined(__APPLE__)
inline constexpr char Platform[] = "Mac";
#elif defined(__aarch64__)
inline constexpr char Platform[] = "LinuxArm64";
#else
inline constexpr char Platform[] = "Linux";
#endif

#if defined(_M_ARM64) || defined(__aarch64__)
inline constexpr char Architecture[] = "arm64";
#else
inline constexpr char Architecture[] = "x64";
#endif
} // namespace Mod::Tools::UnrealHost
