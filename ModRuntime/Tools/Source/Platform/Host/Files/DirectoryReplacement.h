// Copyright (c) 2026 Nelaric Contributors
/** @file DirectoryReplacement.h */
#pragma once

#include <filesystem>

namespace Mod::Platform
{
/// Publishes a staged replacement for an owned directory on one volume.
void ReplaceDirectory(const std::filesystem::path& Incoming, const std::filesystem::path& Destination);
} // namespace Mod::Platform
