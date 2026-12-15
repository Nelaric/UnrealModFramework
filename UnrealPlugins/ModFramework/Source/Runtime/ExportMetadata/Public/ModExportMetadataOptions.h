// Copyright (c) 2026 Nelaric Contributors
/** @file ModExportMetadataOptions.h
 * @brief Defines the settings that drive declaration option export.
 * @details Part of the ExportMetadata module.
 */
#pragma once

#include "CoreMinimal.h"

/// Resolves metadata options shared by declaration tools and authoring UI.
namespace Mod::ExportMetadata
{
/// An export metadata field backed by GameMod configuration.
enum class EOptionKind : uint8
{
	/// API instance scopes.
	APIScope,
	/// API calling-thread policies.
	APIThread,
	/// Individual API permission identifiers.
	APIPermission,
	/// Event source scopes.
	EventSourceScope,
	/// Event publication policies.
	EventPublishRule,
};

/** @brief Reads the project choices shared with Blueprint export details.
 * @par Threading
 * Call on the Game Thread after Unreal config is ready.
 */
class FOptions
{
public:
	/** @brief Loads available choices from the GameMod config hierarchy.
	 * @param Kind Export metadata field to read.
	 * @return Choices in config order, or built-in defaults when the field
	 * is absent. An explicitly cleared field stays empty.
	 * @details Trims each value and skips empty values, values containing
	 * commas, and case-insensitive duplicates.
	 */
	static EXPORTMETADATA_API TArray<FString> Load(EOptionKind Kind);

	/** @brief Tests an identifier against the resolved choices.
	 * @param Kind Export metadata field to check.
	 * @param Value Identifier to check without trimming.
	 * @return True when a nonempty value matches a choice, ignoring case.
	 */
	static EXPORTMETADATA_API bool Contains(EOptionKind Kind, const FString& Value);
};
} // namespace Mod::ExportMetadata
