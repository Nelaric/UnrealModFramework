// Copyright (c) 2026 Nelaric Contributors
/** @file ModSkeletalMeshAvailability.h
 * @brief Resident descriptors for streamable skeletal mesh buffers.
 */
#pragma once

#include "CoreMinimal.h"

class FSkeletalMeshLODRenderData;

/// Skeletal mesh specialization for the running renderer.
namespace ModContent::SkinBuilder
{
/** @brief Writes the LOD descriptors following an external bulk header.
 * @param[in,out] Native Native package stream with name fixups.
 * @param Render CPU buffers already built for the target device.
 * @return True when all resident metadata has been written.
 * @pre Buffer sizes reflect any section split and vertex duplication.
 */
bool WriteAvailability(FArchive& Native, FSkeletalMeshLODRenderData& Render);
} // namespace ModContent::SkinBuilder
