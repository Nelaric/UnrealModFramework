// Copyright (c) 2026 Nelaric Contributors
/** @file ModWasmExecutor.h
 * @brief Factory boundary between ModEnv and the private Wasmtime
 * implementation.
 */
#pragma once

#include "ModEnv.h"

namespace Mod::Wasm
{
/** @brief Returns an unprepared executor exclusively owned by one
 * environment. An unsupported build reports the missing runtime from
 * Prepare.
 * @return A new executor whose lifetime is managed by ModEnv.
 */
TUniquePtr<Env::IModExecutor> MakeExecutor();
} // namespace Mod::Wasm
