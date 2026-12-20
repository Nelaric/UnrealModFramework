// Copyright (c) 2026 Nelaric Contributors
/** @file ModZenWriter.h
 * @brief Encodes Zen export bundles for ModContentWriter.
 * @details The IoStore writer consumes the image and ordered package IDs.
 */
#pragma once

#include "CoreMinimal.h"

/// Native package serialization for prepared Mod content.
namespace ModContent
{
struct FLinkedPackage;
struct FZenPackageImage;

/** @brief Builds an export bundle and the corresponding store metadata.
 * @param Package Immutable image produced by LinkPackage.
 * @param RelativePath Build-relative .uasset or .umap filename.
 * @param OutImage Receives the complete package image on success.
 * @param OutError Receives a diagnostic on failure.
 * @pre Call after host contract acceptance and export stream validation.
 * @validation Checks Zen references, hashes, load order and layout bounds.
 * @failure Leaves OutImage unchanged.
 * @return True on success. External bulk data needs its own IoStore chunk.
 * @note Safe on a worker with exclusive access to both outputs.
 */
bool WriteZenPackage(const FLinkedPackage& Package, const FString& RelativePath, FZenPackageImage& OutImage,
                     FString& OutError);
} // namespace ModContent
