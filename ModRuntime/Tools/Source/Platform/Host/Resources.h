// Copyright (c) 2026 Nelaric Contributors
/** @file Resources.h */
#pragma once

#include <cstddef>
#include <cstdint>

namespace Mod::Platform
{
/// Returns the logical CPU count available to the tool process.
std::size_t AvailableProcessors();
/// Estimates available host memory in bytes for the task budget.
std::uint64_t AvailableMemory();
} // namespace Mod::Platform
