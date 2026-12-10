// Copyright (c) 2026 Nelaric Contributors
/** @file CompilerDialect.h */
#pragma once

#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace Mod::Platform
{
/// Identifies source paths that need staging for the compiler dialect.
bool RequiresShortSourcePath(const std::filesystem::path& Source, std::string_view Format);
/// Detects compiler options whose shared outputs require serialization.
bool HasSharedCompilerOutputs(const std::vector<std::string>& Arguments, std::string_view Format);
} // namespace Mod::Platform
