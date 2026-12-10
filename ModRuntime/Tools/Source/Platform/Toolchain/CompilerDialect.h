// Copyright (c) 2026 Nelaric Contributors
/** @file CompilerDialect.h */
#pragma once

#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace Mod::Platform
{
/// Checks whether a Windows MSVC recipe needs a shorter source path.
bool RequiresShortSourcePath(const std::filesystem::path& Source, std::string_view Format);
/** @brief Detects compiler options that may share output across actions.
 * @details Treats nested response files conservatively because their
 * side effects are not visible in the top-level argument list.
 */
bool HasSharedCompilerOutputs(const std::vector<std::string>& Arguments, std::string_view Format);
} // namespace Mod::Platform
