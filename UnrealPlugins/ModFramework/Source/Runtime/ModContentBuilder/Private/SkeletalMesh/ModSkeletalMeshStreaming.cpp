// Copyright (c) 2026 Nelaric Contributors
/** @file ModSkeletalMeshStreaming.cpp
 * @brief Resolves skeletal LOD limits against the host renderer.
 */
#include "ModSkeletalMeshStreaming.h"

namespace ModContent::SkinBuilder
{
int32 StreamedLodCount(const SkeletalMeshIR::FHeader& Header, const SkeletalMeshIR::FStreaming& Streaming,
                       const FModPlatformProfile& Profile)
{
	if (!Profile.bSkeletalMeshStreaming || Header.LodCount <= 1)
	{
		return 0;
	}

	const FString Platform = Profile.Platform == TEXT("Win64") ? TEXT("Windows") : Profile.Platform;
	const int32 Target = MakeArrayView(SkeletalMeshIR::Platforms)
	                         .IndexOfByPredicate([&Platform](const TCHAR* Value)
	                                             { return Platform.Equals(Value, ESearchCase::CaseSensitive); });
	if (Target == INDEX_NONE)
	{
		return 0;
	}

	// An authored limit overrides the renderer default, never the manager.
	const uint8 Limit = Streaming.Limits[Target];
	if (Limit == SkeletalMeshIR::HostDefault)
	{
		return Profile.bStreamSkeletalMeshLodsByDefault ? Header.LodCount - 1 : 0;
	}
	return Limit < Header.LodCount ? int32(Limit) : 0;
}
} // namespace ModContent::SkinBuilder
