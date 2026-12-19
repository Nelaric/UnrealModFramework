// Copyright (c) 2026 Nelaric Contributors
/** @file ModStaticMeshAvailability.h
 * @brief Resident metadata for streamed static mesh draw buffers.
 */
#pragma once

#include "ModStaticMeshFormat.h"

namespace ModContent::StaticMeshBuilder
{
/** @brief Writes native LOD metadata after the external bulk header.
 * @param[in,out] Native Persistent export archive for UE 5.6.
 * @param Lod Validated source dimensions and buffer layout.
 * @param IndexBytes Byte size of the triangle index buffer alone.
 * @param DepthBytes Byte size of the depth-only index buffer alone.
 * @pre Both byte sizes come from the actual target buffers.
 * @post The caller appends the three buffer memory counters.
 */
void WriteAvailability(FArchive& Native, const StaticMeshIR::FLod& Lod, uint32 IndexBytes, uint32 DepthBytes);
} // namespace ModContent::StaticMeshBuilder
