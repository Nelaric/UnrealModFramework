// Copyright (c) 2026 Nelaric Contributors
/** @file ModSurfacePreshader.h
 * @brief Builds target uniform expressions for parameterized surfaces.
 */
#pragma once

#include "Material/ModSurfaceProgram.h"

/// Native material maps derived from the installed shader templates.
namespace ModContent::MaterialMaps
{
/** @brief Compiles a stack program for each host uniform output.
 * @details Additive surfaces combine tint and opacity in one program.
 * Both roots and the final append share one expansion budget.
 * @param Surface Validated portable expression graph and parameter leaves.
 * @param Target Host feature level and rendering path settings.
 * @param QualityLevel UE material quality index, or four for Default.
 * @param FirstInputIndex Start of the appended numeric parameter table.
 * @param ColorCode Receives code for RGB, or RGBA on additive surfaces.
 * @param RoughnessCode Receives a scalar program or no bytes for unlit.
 * @param AtlasCode Receives the optional float4 coordinate program.
 * @param TransformCode Receives the UV and vertex offset programs.
 * @param Error Describes the first unsupported binding or expression.
 * @return True on success. Outputs remain unchanged on failure.
 * @validation The native parameter indices come from the host. Only
 * bounded numeric instructions are generated from the portable nodes.
 */
bool CompileSurfacePreshaders(const SurfaceIR::FProgram& Surface, const SurfaceIR::FTarget& Target, int32 QualityLevel,
                              int32 FirstInputIndex, TArray<uint8>& ColorCode, TArray<uint8>& RoughnessCode,
                              TArray<uint8>& AtlasCode, TArray<uint8> (&TransformCode)[SurfaceIR::TransformCount],
                              FString& Error);
} // namespace ModContent::MaterialMaps
