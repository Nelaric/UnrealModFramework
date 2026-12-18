// Copyright (c) 2026 Nelaric Contributors
/** @file ModWasmExecutor.h
 * @brief Factory boundary between ModEnv and the private Wasmtime
 * implementation.
 */
#pragma once

#include "ModEnv.h"

namespace Mod::Wasm
{
/// Stable ID shared by the module registration and factory.
inline const Env::FExecutorId ExecutorId{TEXT("Wasm")};

/** @brief Check the private descriptor and module framing without
 * initializing Wasmtime.
 * @param Program Files and declarations for this executor only.
 * @param Error Receives a diagnostic on rejection.
 * @return True for a supported module with valid metadata and
 * implementation entries.
 */
bool ValidateProgram(const Env::FProgramView& Program, FString& Error);

/** @brief Returns an unprepared executor exclusively owned by one
 * environment. An unsupported build reports the missing runtime from
 * Prepare.
 * @return A new executor whose lifetime is managed by ModEnv.
 */
TUniquePtr<Env::IModExecutor> MakeExecutor();
} // namespace Mod::Wasm
