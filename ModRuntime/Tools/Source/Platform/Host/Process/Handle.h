// Copyright (c) 2026 Nelaric Contributors
/** @file Handle.h */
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
	HANDLE Value = nullptr;
	~Handle();
};
#endif
} // namespace Mod::BuildTool
