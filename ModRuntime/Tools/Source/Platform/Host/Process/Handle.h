// Copyright (c) 2026 Nelaric Contributors
/** @file Handle.h
 * @brief Owns a native process-related handle.
 * @details Part of ModTool's platform adapters.
 */
#pragma once

#ifdef _WIN32
#include <Windows.h>
#endif

namespace Mod::BuildTool
{
#ifdef _WIN32
/// Closes the owned Windows handle on scope exit when present.
struct Handle
{
	/// Stores the handle used by the handle.
	HANDLE Value = nullptr;
	/// Releases resources owned by the handle.
	~Handle();
};
#endif
} // namespace Mod::BuildTool
