// Copyright (c) 2026 Nelaric Contributors
/** @file CompilerDialect.h
 * @brief Selects argument conventions for the supported compilers.
 * @details Part of ModTool's platform adapters.
 */
#pragma once

#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace Mod::Platform
{
/** @brief Checks whether a Windows MSVC recipe needs a shorter source path.
 * @param Source Filesystem path supplied as source for the native host tools.
 * @param Format Format supplied for the current operation.
 * @return Whether the native host tools accepted the requested operation.
 */
bool RequiresShortSourcePath(const std::filesystem::path& Source, std::string_view Format);
/** @brief Detects compiler options that may share output across actions.
 * @details Treats nested response files conservatively because their
 * side effects are not visible in the top-level argument list.
 * @param Arguments Arguments supplied to the selected tool or process.
 * @param Format Format supplied for the current operation.
 * @return True when the shared compiler outputs condition holds.
 */
bool HasSharedCompilerOutputs(const std::vector<std::string>& Arguments, std::string_view Format);
} // namespace Mod::Platform
