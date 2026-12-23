// Copyright (c) 2026 Nelaric Contributors
/** @file ModStaticMeshStreaming.cpp
 * @brief Resolves each mesh's streaming limit against its host LOD group.
 */
#include "ModStaticMeshStreaming.h"

namespace ModContent::StaticMeshBuilder
{
int32 StreamedLodCount(const StaticMeshIR::FHeader& Header, const StaticMeshIR::FStreaming& Streaming, int32 Target,
                       const FModPlatformProfile& Profile)
{
	if (!Profile.bStaticMeshStreaming || Header.LodCount <= 1 || Target < 0 ||
	    Target >= int32(UE_ARRAY_COUNT(StaticMeshIR::Platforms)))
	{
		return 0;
	}

	const int32* DefaultCount = Profile.StaticMeshStreamedLods.Find(Streaming.Group);
	if (!DefaultCount)
	{
		DefaultCount = Profile.StaticMeshStreamedLods.Find(TEXT("none"));
	}
	if (!DefaultCount || *DefaultCount == INDEX_NONE)
	{
		return 0;
	}

	// An override replaces the count only for a group that supports streaming.
	const uint8 Limit = Streaming.Limits[Target];
	const int32 Requested = Limit == StaticMeshIR::GroupDefault ? *DefaultCount : int32(Limit);
	return FMath::Clamp(Requested, 0, Header.LodCount - 1);
}
} // namespace ModContent::StaticMeshBuilder
