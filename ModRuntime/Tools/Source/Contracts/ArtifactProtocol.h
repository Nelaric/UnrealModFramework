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
inline constexpr ArtifactFormat GeneratedArtifacts{"UMF.GeneratedArtifacts", 5};
/// Records the host context selected for the artifact protocol.
inline constexpr ArtifactFormat HostContext{"UMF.ModHostContext", 2};
/// Records the host link receipt selected for the artifact protocol.
inline constexpr ArtifactFormat HostLinkReceipt{"UMF.ModHostLinkReceipt", 1};
/// Records the linked artifacts selected for the artifact protocol.
inline constexpr ArtifactFormat LinkedArtifacts{"UMF.ModHostLinkedArtifacts", 2};
/// Records the SDK contract selected for the artifact protocol.
inline constexpr ArtifactFormat SDKContract{"UMF.SdkContract", 4};
/// Records the client ABI selected for the artifact protocol.
inline constexpr ArtifactFormat ClientABI{"UMF.ClientABI", 4};
} // namespace Mod::Tools::ArtifactProtocol
