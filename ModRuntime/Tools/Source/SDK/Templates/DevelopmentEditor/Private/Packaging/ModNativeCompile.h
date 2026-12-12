// Copyright (c) 2026 Nelaric Contributors
/** @file ModNativeCompile.h
 * @brief Links SDK implementations into one portable Mod program.
 */
#pragma once

#include "CoreMinimal.h"

namespace Mod::Editor
{
struct FModNativeSources;

/** @brief Compiles C++ once for all UE Cook targets.
 * @param Sources Borrowed snapshot with the SDK registration unit.
 * @param SDK Installed author SDK root with its compiler and contract.
 * @param Work Private workspace retained until the archive is written.
 * @param Deadline Absolute FPlatformTime::Seconds limit shared by
 * packaging.
 * @param OutWasm Receives the module path under Work only on success.
 * @param OutError Identifies the source, dependency or process failure.
 * @pre Blueprint-only callers skip this operation.
 * @return False with OutWasm empty for missing units, timeout or invalid
 * compiler output.
 */
bool CompileModWasm(const FModNativeSources& Sources, const FString& SDK, const FString& Work, double Deadline,
                    FString& OutWasm, FString& OutError);
} // namespace Mod::Editor
