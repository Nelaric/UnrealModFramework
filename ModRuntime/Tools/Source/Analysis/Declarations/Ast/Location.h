// Copyright (c) 2026 Nelaric Contributors
/** @file Location.h
 * @brief Represents a source file and offset reported by libclang.
 * @details Part of ModTool's declaration analysis.
 */
#pragma once

#include <filesystem>

namespace Mod::HeaderTool
{
namespace fs = std::filesystem;

/// A source path and a zero-based file byte offset.
struct Location
{
	/// Filesystem location for file used by the location.
	fs::path File;
	/// Position of the entry within the associated input.
	unsigned Offset = 0;
};
} // namespace Mod::HeaderTool
