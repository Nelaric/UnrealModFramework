// Copyright (c) 2026 Nelaric Contributors
/** @file Location.h */
#pragma once

#include <filesystem>

namespace Mod::HeaderTool
{
namespace fs = std::filesystem;

/// A source path and a zero-based file byte offset.
struct Location
{
	fs::path File;
	unsigned Offset = 0;
};
} // namespace Mod::HeaderTool
