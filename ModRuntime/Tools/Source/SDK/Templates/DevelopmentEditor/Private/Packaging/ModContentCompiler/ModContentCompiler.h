// Copyright (c) 2026 Nelaric Contributors
/** @file ModContentCompiler.h
 * @brief Builds portable source and object sections after GUID migration.
 */
#pragma once

#include "ModPortableContent.h"

class FJsonObject;

/// Authoring operations that run in the SDK editor's package commandlet.
namespace Mod::Editor
{
struct FProjectModStage;

/** @brief Validates the SDK contract and compiles all staged packages.
 * @param Stage Migrated plugin with its saved package mapping.
 * @param SDK Directory of the owning authoring plugin.
 * @param Settings Author settings embedded by the SDK generator.
 * @param Deadline Absolute FPlatformTime deadline.
 * @param Out Receives the bound L0 sources and L1 objects only on success.
 * @param Error First failure during collection or compilation.
 * @pre Call on the game thread after namespace migration.
 * @return False on timeout, incompatible protocol or any invalid asset.
 */
bool CompilePortableContent(const FProjectModStage& Stage, const FString& SDK, const FJsonObject& Settings,
                            double Deadline, ModContent::FPortablePayload& Out, FString& Error);
} // namespace Mod::Editor
