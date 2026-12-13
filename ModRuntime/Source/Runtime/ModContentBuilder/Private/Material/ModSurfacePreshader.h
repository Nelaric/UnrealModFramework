// Copyright (c) 2026 Nelaric Contributors
/** @file ModSurfacePreshader.h
 * @brief Builds target uniform expressions for parameterized surfaces.
 */
#pragma once

#include "Material/ModSurfaceProgram.h"

/// Native material maps derived from the installed shader templates.
namespace ModContent::MaterialMaps
{
/** @brief Compiles an independent stack program for each numeric output.
 * @param Surface Validated portable expression graph and parameter leaves.
 * @param FeatureLevel Target shader feature level.
 * @param QualityLevel UE material quality index, or four for Default.
 * @param VectorParameterIndex Captured host index for the color parameter.
 * @param ScalarParameterIndex Captured host index for the scalar parameter.
 * @param FirstInputIndex Start of the appended numeric parameter table.
 * @param ColorCode Receives a program returning three float components.
 * @param RoughnessCode Receives a scalar program or no bytes for unlit.
 * @param Error Describes the first unsupported binding or expression.
 * @return True on success. Both outputs remain unchanged on failure.
 * @validation The native parameter indices come from the host. Only
 * bounded numeric instructions are generated from the portable nodes.
 */
bool CompileSurfacePreshaders(const SurfaceIR::FProgram& Surface, FStringView FeatureLevel, int32 QualityLevel,
                              int32 VectorParameterIndex, int32 ScalarParameterIndex, int32 FirstInputIndex,
                              TArray<uint8>& ColorCode, TArray<uint8>& RoughnessCode, FString& Error);
} // namespace ModContent::MaterialMaps
