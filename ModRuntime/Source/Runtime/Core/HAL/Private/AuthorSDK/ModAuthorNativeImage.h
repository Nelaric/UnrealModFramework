// Copyright (c) 2026 Nelaric Contributors
/** @file ModAuthorNativeImage.h
 * @brief Validates native images before author packages are staged.
 * @details Part of the HAL module.
 */
#pragma once

#include "CoreMinimal.h"

/// Coordinates Editor-side authoring and packaging operations.
namespace Mod::Editor
{
/**
 * @brief Checks a compiled extension before adding it to an author package.
 * @param Library File produced by the selected target compiler.
 * @param Platform Target platform name from the package manifest.
 * @param Architecture Target CPU, either x64 or arm64.
 * @param bReflected Whether the extension requires the v2 registration call.
 * @param OutError Receives the diagnostic on failure.
 * @return True if the image fits the target and provides registration.
 */
bool ValidateAuthorNativeImage(const FString& Library, const TCHAR* Platform, const TCHAR* Architecture,
                               bool bReflected, FString& OutError);
} // namespace Mod::Editor
