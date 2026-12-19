// Copyright (c) 2026 Nelaric Contributors
/** @file ModLuaApi.h
 * @brief Private C++ linkage isolates the interpreter from other UE plugins
 * shipping Lua.
 */
#pragma once

#include <stddef.h>
#include <stdio.h>
#include <stdarg.h>
#include <limits.h>
#include <float.h>

/// The interpreter and all its callers use the same namespaced C++ ABI.
namespace UMFLua55
{
// clang-format off
#include "lua.h"
#include "lauxlib.h"
#include "lualib.h"
// clang-format on
static_assert(sizeof(lua_Integer) == 8 && sizeof(lua_Number) == 8);
} // namespace UMFLua55
