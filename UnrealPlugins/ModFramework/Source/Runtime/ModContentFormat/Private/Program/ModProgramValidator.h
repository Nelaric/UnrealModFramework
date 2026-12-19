// Copyright (c) 2026 Nelaric Contributors
/** @file ModProgramValidator.h
 * @brief Validates relocatable Kismet programs before native linking.
 */
#pragma once

#include "CoreMinimal.h"

/// Checks shared by the portable compiler and the player.
namespace ModContent
{
struct FPortableContent;

/** @brief Parses generated fields, function bodies and control transfers.
 * @param Content All packages of a single admitted Mod.
 * @param Error Receives the offending package and export on failure.
 * @pre ValidateGraph checked indices, object ownership and all fixup spans.
 * @pre ValidateProperties checked the extent of each tagged prefix.
 * @validation Checks the script schema, operand boundaries, symbolic
 * references and VM offsets. Host policy owns external API permissions.
 * @return True if all supported programs are structurally valid.
 */
bool ValidatePrograms(const FPortableContent& Content, FString& Error);
} // namespace ModContent
