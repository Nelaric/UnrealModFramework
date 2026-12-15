// Copyright (c) 2026 Nelaric Contributors
/** @file Resources.h
 * @brief Resolves resources bundled with the host tool.
 * @details Part of ModTool's platform adapters.
 */
#pragma once

#include <cstddef>
#include <cstdint>

namespace Mod::Platform
{
/** @brief Returns the logical CPU count available to the tool process.
 * @return Available processors value produced by the operation.
 */
std::size_t AvailableProcessors();
/** @brief Estimates available host memory in bytes for the task budget.
 * @return Uint 64 t result for available memory.
 */
std::uint64_t AvailableMemory();
} // namespace Mod::Platform
