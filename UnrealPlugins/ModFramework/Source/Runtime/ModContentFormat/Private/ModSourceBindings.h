// Copyright (c) 2026 Nelaric Contributors
/** @file ModSourceBindings.h
 * @brief Binds source package files to portable graphs and streaming cells.
 */
#pragma once

#include "CoreMinimal.h"

/// Private checks that span the source and portable streams.
namespace ModContent
{
struct FPortableContent;

/** @brief Verifies the ownership of every migrated source file.
 * @param Paths Case-insensitively sorted, unique source inventory paths.
 * @param Content Graph in case-sensitive package order.
 * @param Error Receives a diagnostic on failure.
 * @pre Paths and source file types are valid and ValidateGraph succeeded.
 * @validation Verifies ownership, map and cell contributions, sidecars
 * and directory aliases.
 * @return False for missing, duplicated, misplaced or unclaimed files.
 */
bool ValidateSourceBindings(TConstArrayView<FString> Paths, const FPortableContent& Content, FString& Error);
} // namespace ModContent
