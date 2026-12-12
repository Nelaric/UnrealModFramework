// Copyright (c) 2026 Nelaric Contributors
/** @file ArtifactProtocol.h
 * @brief Defines the version tags and paths for tool artifacts.
 * @details Part of ModTool's native tool contracts.
 */
#pragma once

/// Defines versioned artifact formats exchanged by the tools.
namespace Mod::Tools::ArtifactProtocol
{
/// A document's format tag and current schema version.
struct ArtifactFormat
{
	/// Name by which this record is identified in ModTool's native tool contracts.
	const char* Name;
	/// Version used to select the supported contract.
	int Version;
};

/// Records the generated artifacts selected for the artifact protocol.
inline constexpr ArtifactFormat GeneratedArtifacts{"UMF.GeneratedArtifacts", 0};
/// Records the SDK contract selected for the artifact protocol.
inline constexpr ArtifactFormat SDKContract{"UMF.SdkContract", 0};
/// Records the client ABI selected for the artifact protocol.
inline constexpr ArtifactFormat ClientABI{"UMF.ClientABI", 0};
} // namespace Mod::Tools::ArtifactProtocol
