// Copyright (c) 2026 Nelaric Contributors
/** @file ModStaticMeshStreaming.h
 * @brief Selects the streamed prefix of a portable static mesh.
 */
#pragma once

#include "ModContentBuilder.h"
#include "ModStaticMeshFormat.h"

/// Static mesh layout decisions for the running host.
namespace ModContent::StaticMeshBuilder
{
/** @brief Selects the highest detail LODs to store as external buffers.
 * @param Header Validated mesh descriptor.
 * @param Streaming Validated LOD group and platform overrides.
 * @param Target Index in the static mesh platform table.
 * @param Profile Snapshot of the host streaming manager and LOD groups.
 * @return Number of streamed LODs, or zero for an unsupported target.
 * @post At least the coarsest level remains resident.
 */
int32 StreamedLodCount(const StaticMeshIR::FHeader& Header, const StaticMeshIR::FStreaming& Streaming, int32 Target,
                       const FModPlatformProfile& Profile);
} // namespace ModContent::StaticMeshBuilder
