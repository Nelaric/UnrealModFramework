// Copyright (c) 2026 Nelaric Contributors
/** @file ModRegistryWriter.h
 * @brief Converts portable exports to the host's cooked AssetRegistry.bin.
 */
#pragma once

#include "CoreMinimal.h"

/// Native metadata generated alongside the linked package files.
namespace ModContent
{
struct FPortableContent;

/** @brief Encodes searchable assets in a private registry image.
 * @param Content Admitted package graph after namespace migration.
 * @param Out Receives the complete cooked registry on success.
 * @param Error Receives the failure diagnostic.
 * @pre ValidateGraph has checked class paths, bounds, soft references
 * and the uniqueness of assets and tags.
 * @validation Checks typed bundles, primary IDs and the mount size limit.
 * @failure Leaves Out unchanged. Does not modify the global registry or
 * load any object.
 * @return True for a registry encoded for FAssetRegistryState::Load.
 */
bool WriteAssetRegistry(const FPortableContent& Content, TArray<uint8>& Out, FString& Error);
} // namespace ModContent
