// Copyright (c) 2026 Nelaric Contributors
/** @file ModWasmExecutor.h
 * @brief Factory boundary between ModEnv and the private Wasmtime
 * implementation.
 */
#pragma once

#include "ModEnv.h"

namespace Mod::Wasm
{
/** @brief Create a fresh WASM backend for one environment.
 * @return Exclusive ownership of an unprepared executor. On unsupported
 * builds Prepare reports the missing runtime.
 */
TUniquePtr<Env::IModExecutor> MakeExecutor();
} // namespace Mod::Wasm
