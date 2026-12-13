// Copyright (c) 2026 Nelaric Contributors
/** @file ModNativeCompile.h
 * @brief Links the prepared SDK implementations into one portable Mod
 * program.
 */
#pragma once

#include "CoreMinimal.h"

namespace Mod::Editor
{
struct FModNativeSources;

/** @brief Compiles all C++ implementations once, independently of UE Cook
 * targets.
 * @param Sources Borrowed snapshot including the SDK-generated registration
 * unit.
 * @param SDK Root of the installed author SDK containing its compiler and
 * contract.
 * @param Work Caller-owned private workspace, retained until the archive is
 * written.
 * @param Deadline Absolute FPlatformTime::Seconds deadline shared with
 * packaging.
 * @param OutWasm Receives the module path under Work only on success.
 * @param OutError Receives the source, dependency or process failure on
 * error.
 * @return False with OutWasm empty on missing units, timeout or invalid
 * output. Blueprint-only callers skip this operation.
 */
bool CompileModWasm(const FModNativeSources& Sources, const FString& SDK, const FString& Work, double Deadline,
                    FString& OutWasm, FString& OutError);
} // namespace Mod::Editor
