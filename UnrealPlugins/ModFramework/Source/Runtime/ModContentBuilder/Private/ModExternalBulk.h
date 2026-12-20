// Copyright (c) 2026 Nelaric Contributors
/** @file ModExternalBulk.h
 * @brief Resource-local byte bulk records for both native loaders.
 */
#pragma once

#include "ModContentBuilder.h"

/// Native resources specialized before package linking.
namespace ModContent
{
/// Shared bound on the sum of name and external offset fixups per resource.
inline constexpr int32 MaxResourceFixups = 4 * 1024 * 1024;

/// Bytes occupied by the compact flags, count, size and 64-bit offset.
inline constexpr int32 ExternalBulkHeaderSize = 20;

/** @brief Appends a compact header and its external byte payload.
 * @param Writer Native archive at the end of Artifact.Bytes.
 * @param Artifact Owner of both streams and their local fixups.
 * @param Size Exact number of bytes to append to Artifact.Bulk.
 * @param WriteData Appends the payload in order through a bounded archive.
 * @return True if both the payload and its header were written in full.
 * @post The stored offset is relative to the resource until package linking.
 */
bool WriteExternalBulk(FArchive& Writer, FResourceArtifact& Artifact, int32 Size,
                       TFunctionRef<bool(FArchive&)> WriteData);

/** @brief Validates external headers before caching or package relocation.
 * @param Artifact Built or authenticated resource with ordered name fixups.
 * @pre All name fixups have been validated against the native bytes.
 * @return True if every external byte belongs to exactly one header and
 * no header overlaps another header or a name fixup.
 */
bool ValidateExternalBulk(const FResourceArtifact& Artifact);
} // namespace ModContent
