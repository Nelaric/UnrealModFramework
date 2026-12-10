// Copyright (c) 2026 Nelaric Contributors
/** @file ArtifactProtocol.h */
#pragma once

namespace Mod::Tools::ArtifactProtocol
{
/// A document's format tag and current schema version.
struct ArtifactFormat
{
	const char* Name;
	int Version;
};

inline constexpr ArtifactFormat GeneratedArtifacts{"UMF.GeneratedArtifacts", 5};
inline constexpr ArtifactFormat HostContext{"UMF.ModHostContext", 2};
inline constexpr ArtifactFormat HostLinkReceipt{"UMF.ModHostLinkReceipt", 1};
inline constexpr ArtifactFormat LinkedArtifacts{"UMF.ModHostLinkedArtifacts", 2};
inline constexpr ArtifactFormat SDKContract{"UMF.SdkContract", 4};
inline constexpr ArtifactFormat ClientABI{"UMF.ClientABI", 4};
} // namespace Mod::Tools::ArtifactProtocol
