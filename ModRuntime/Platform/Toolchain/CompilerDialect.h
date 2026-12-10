// Copyright (c) 2026 Nelaric Contributors
#pragma once

#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace Mod::Platform
{
bool RequiresShortSourcePath(const std::filesystem::path& Source, std::string_view Format);
bool HasSharedCompilerOutputs(const std::vector<std::string>& Arguments, std::string_view Format);
} // namespace Mod::Platform
