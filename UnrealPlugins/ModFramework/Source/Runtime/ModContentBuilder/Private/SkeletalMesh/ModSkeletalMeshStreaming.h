// Copyright (c) 2026 Nelaric Contributors
/** @file ModSkeletalMeshStreaming.h
 * @brief Selects the streamed prefix of a portable skeletal mesh.
 */
#pragma once

#include "ModContentBuilder.h"
#include "SkeletalMesh/ModSkeletalMeshFormat.h"

/// Skeletal mesh layout decisions for the running host.
namespace ModContent::SkinBuilder
{
/** @brief Selects which high detail levels can use external buffers.
 * @param Header Validated mesh descriptor.
 * @param Streaming Per-platform limits from the portable mesh.
 * @param Profile Host streaming capability and renderer default.
 * @return Number of streamed levels, or zero for a resident mesh.
 * @post At least the coarsest level remains resident.
 */
int32 StreamedLodCount(const SkeletalMeshIR::FHeader& Header, const SkeletalMeshIR::FStreaming& Streaming,
                       const FModPlatformProfile& Profile);
} // namespace ModContent::SkinBuilder
