// Copyright (c) 2026 Nelaric Contributors
/** @file ModPackageCache.h
 * @brief Encodes native package cache entries for ModContentWriter.
 * @details The enclosing MDDC authenticates the entry and its input key.
 */
#pragma once

#include "Containers/ModIoStoreWriter.h"

/// Native package assembly and authenticated reuse before container layout.
namespace ModContent
{
struct FPortablePackage;

/// Owns one Zen bundle or a split legacy package, plus external bulk data.
struct FNativePackage
{
	/// Full package header for a legacy target, empty for Zen.
	TArray<uint8> LegacyHeader;
	/// Legacy export file including its terminal package tag.
	TArray<uint8> LegacyExports;
	/// Export bundle and package store metadata for an IoStore target.
	FZenPackageImage Zen;
	/// Optional ordinary bulk data in the default cooked group.
	TArray<uint8> Bulk;
};

/** @brief Restores one native package from the authenticated MDDC.
 * @param Source Admitted portable package before resource expansion.
 * @param Key Package input digest computed before materialization.
 * @param bIoStore Whether a Zen export bundle is required.
 * @param Out Receives the owned native package on success.
 * @pre The key covers all package, target and writer inputs.
 * @validation Checks package identity, layout and all stored spans.
 * @post The caller supplies the current build-relative staged filename.
 * @return False on miss or malformed metadata. Leaves Out unchanged.
 */
bool ReadCachedPackage(const FPortablePackage& Source, const FString& Key, bool bIoStore, FNativePackage& Out);

/** @brief Offers an independently reusable native package to the MDDC.
 * @param PackageName Long virtual package name, independent of the mount.
 * @param Key Digest of the unmodified package and all build inputs.
 * @param Package Fresh, validated writer output, exclusively owned.
 * @pre Exactly one backend is populated. No outstanding byte views.
 * @validation Bounds the cache record before appending its metadata.
 * @post Preserves all package bytes. Storage addresses can change.
 * @failure Skips oversized or unwritable entries. Packaging may continue.
 */
void CacheNativePackage(const FString& PackageName, const FString& Key, FNativePackage& Package);
} // namespace ModContent
