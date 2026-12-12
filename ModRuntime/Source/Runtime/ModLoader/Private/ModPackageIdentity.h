// Copyright (c) 2026 Nelaric Contributors
/** @file ModPackageIdentity.h
 * @brief Shares package identity conversion between manifest, policy and
 * lifecycle code.
 */
#pragma once

#include "Containers/UnrealString.h"
#include "Misc/Guid.h"

/// Internal conversions at the boundaries of the canonical Mod ID namespace.
namespace Mod::Loader::Private
{
/** @brief Parses a nonzero GUID in either supported external spelling.
 * @param Text A GUID with 32 hexadecimal digits and optional standard
 * hyphens.
 * @param OutGuid Receives the parsed GUID on success.
 * @return False for invalid or zero GUIDs.
 */
inline bool ParseModGuid(const FString& Text, FGuid& OutGuid)
{
	return (FGuid::ParseExact(Text, EGuidFormats::Digits, OutGuid) ||
	        FGuid::ParseExact(Text, EGuidFormats::DigitsWithHyphens, OutGuid)) &&
	       OutGuid.IsValid();
}

/** @brief Converts a host-supplied identifier into a lookup key.
 * @param Text A GUID or legacy ID from configuration or an explicit request.
 * @return Lowercase GUID digits or the lowercase legacy ID.
 */
inline FString CanonicalModId(const FString& Text)
{
	FGuid Guid;
	return ParseModGuid(Text, Guid) ? Guid.ToString(EGuidFormats::Digits).ToLower() : Text.ToLower();
}

/** @brief Reads the identity of a bound instance, including while its lease
 * drains.
 * @pre Call on the Game Thread with the instance's canonical Mod ID.
 * @param ModId Lookup key from the instance binding.
 * @return The mounted GUID, invalid for a missing record or v5 ID even if
 * it looks like a GUID.
 */
FGuid FindMountedGuid(const FString& ModId);
} // namespace Mod::Loader::Private
