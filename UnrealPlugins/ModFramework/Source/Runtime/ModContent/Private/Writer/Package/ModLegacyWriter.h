// Copyright (c) 2026 Nelaric Contributors
/** @file ModLegacyWriter.h
 * @brief Encodes a linked package for the native split-file loader.
 * @details The container layer adds the file extensions and mount point.
 */
#pragma once

#include "CoreMinimal.h"

/// Native package serialization.
namespace ModContent
{
struct FLinkedPackage;

/** @brief Writes the legacy package header and the corresponding export file.
 * @param Package Image produced by LinkPackage.
 * @param Header Receives the .uasset or .umap bytes.
 * @param Exports Receives the .uexp bytes including the trailing package
 * tag.
 * @param Error Receives a diagnostic on failure.
 * @pre Package is immutable and Header and Exports are distinct buffers.
 * @validation Checks header and absolute offsets against the installed
 * package protocol.
 * @failure Leaves both output buffers unchanged.
 * @return True on success. The caller writes Package.Bulk as .ubulk when
 * nonempty.
 */
bool WriteLegacyPackage(const FLinkedPackage& Package, TArray<uint8>& Header, TArray<uint8>& Exports, FString& Error);
} // namespace ModContent
