// Copyright (c) 2026 Nelaric Contributors
/** @file ModCacheTrust.h
 * @brief Authenticates commits independently of the cache directory.
 */
#pragma once

#include "CoreMinimal.h"

/// Local authentication, separate from game signing and Mod admission.
namespace ModContent::CacheTrust
{
/// Width in bytes of the HMAC-SHA256 authenticator on a cache commit.
inline constexpr int32 TagSize = 32;

/** @brief Appends an authenticator to a trusted commit record.
 * @param Record Domain, admitted input key and every output digest.
 * @pre Records come from the builder, never directly from disk.
 * @return True on success. Record is unchanged on error.
 */
bool Seal(TArray<uint8>& Record);

/** @brief Authenticates an untrusted commit record before its fields are used.
 * @param Record Bounded metadata and a trailing authenticator.
 * @return Whether the authenticator matches this game's local credentials.
 */
bool Verify(TConstArrayView<uint8> Record);
} // namespace ModContent::CacheTrust
