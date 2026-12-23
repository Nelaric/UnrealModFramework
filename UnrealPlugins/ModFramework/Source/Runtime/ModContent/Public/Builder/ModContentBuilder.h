// Copyright (c) 2026 Nelaric Contributors
/** @file ModContentBuilder.h
 * @brief Immutable host capabilities and bounded outputs used by worker-side
 * resource builders.
 */
#pragma once

#include "ModPortableContent.h"

/// Runtime specialization of platform-neutral resources.
namespace ModContent
{
struct FMaterialMapCatalog;
struct FNiagaraMapCatalog;
struct FRenderTargetLimits;

/// Resolved device settings for one UE texture group.
struct FTextureGroupSettings
{
	/// Asset-independent bias for ordinary mips.
	int64 Bias = 0;
	/// Asset-independent bias for virtual mips.
	int64 VirtualBias = 0;
	/// Minimum allowed top mip extent as a power of two.
	int32 MinLod = 0;
	/// Maximum allowed top mip extent as a power of two.
	int32 MaxLod = 0;
	/// Maximum virtual texture size as a power of two.
	int32 MaxVirtualLod = 0;
	/// Inherited mip generation disables physical mip chains.
	bool bNoMips = false;
	/// The group loads only the highest resolution mip.
	bool bOnlyFirst = false;
};

/// Target facts captured from the host before worker dispatch.
struct FModPlatformProfile
{
	/// UBT game platform from the host release.
	FString Platform;
	/// Canonical process architecture.
	FString Architecture;
	/// Actual dynamic rendering backend.
	FString RHI;
	/// Native shader platform format selected by the running renderer.
	FString ShaderFormat;
	/// Active render feature level.
	FString FeatureLevel;
	/// Embedded host content protocol digest.
	FString ContractDigest;
	/// Whether the native loader expects Zen packages.
	bool bIoStore = false;
	/// Native material resources captured before worker dispatch.
	TSharedPtr<const FMaterialMapCatalog, ESPMode::ThreadSafe> MaterialMaps;
	/// Verified Niagara compute bindings for the active shader platform.
	TSharedPtr<const FNiagaraMapCatalog, ESPMode::ThreadSafe> NiagaraMaps;
	/// Color target dimensions and usage flags reported by the active RHI.
	TSharedPtr<const FRenderTargetLimits, ESPMode::ThreadSafe> RenderTargets;
	/// Texture formats accepted by this running RHI.
	TArray<FString> PixelFormats;
	/// Active device group policies keyed by engine enum identifier.
	TMap<FString, FTextureGroupSettings> TextureGroups;
	/// Device texture extent limit.
	int32 MaxTextureDimension = 0;
	/// Desktop mesh protocol includes the optional mobile minimum LOD.
	bool bKeepMobileMinLOD = false;
	/// The host manager can stream static mesh buffers from mounted packages.
	bool bStaticMeshStreaming = false;
	/// Lowercase LOD group to default streamed count. INDEX_NONE disables it.
	TMap<FString, int32> StaticMeshStreamedLods;
	/// Hardware ray tracing is enabled for this host.
	bool bRayTracing = false;
	/// Target supports native distance field volume data.
	bool bDistanceFields = false;
	/// Lumen representations are enabled for this platform.
	bool bLumen = false;
	/// Target supports Nanite rendering.
	bool bNanite = false;
	/// Desktop skeletal meshes include the mobile minimum LOD field.
	bool bKeepSkeletalMobileMinLOD = false;
	/// The host manager allows skeletal mesh LOD streaming.
	bool bSkeletalMeshStreaming = false;
	/// Renderer default for skeletal meshes without an authored override.
	bool bStreamSkeletalMeshLodsByDefault = false;
	/// Maximum size of a skin section bone map.
	int32 MaxSkinBones = 0;
	/// Project bone limit for LODs that inherit the renderer default.
	int32 DefaultBoneInfluenceLimit = 0;
	/// Whether the GPU skin vertex factory supports variable influence counts.
	bool bUnlimitedBoneInfluences = false;
	/// Influence count above which the variable skin layout is used.
	int32 UnlimitedInfluencesThreshold = 0;
	/// Skin cache tangent recomputation policy.
	int32 RecomputeTangents = 0;
	/// Device profile requests reduction of eligible bone tracks.
	bool bStripAnimationFrames = false;
	/// Also allow reduction for clips with an odd number of intervals.
	bool bStripOddAnimationFrames = false;
	/// Collision trace policy when a body delegates to the game.
	uint8 DefaultShapeComplexity = 1;
	/// Whether physics queries consume face UV coordinates.
	bool bSupportUVFromHitResults = false;
	/// Host compression overrides that participate in UE audio format names.
	FString AudioFormatSuffix;
	/// Sample rate limits in the target's audio quality order.
	TArray<int32> AudioSampleRates;
	/// Maximum target streaming chunk size in bytes.
	int32 AudioChunkSize = 0;
	/// Host preference for assets using project-defined compression.
	FString ProjectAudioFormat;
	/// Target multiplier applied to authored codec quality.
	float AudioQualityModifier = 1.f;
	/// Fallback duration when no preload length was authored.
	float FirstAudioChunkSeconds = 0.f;
	/// The active audio device has registered a UE Opus decoder.
	bool bOpusAudio = false;
	/// The host permits embedding the first packet-bearing chunk.
	bool bInlineFirstAudioChunk = false;
	/// Unresolved loading policies default to priming or retention.
	bool bPreloadAudioByDefault = false;
	/// Whether the native SoundWave reader expects streaming data.
	bool bAudioStreaming = false;
	/// UE data-driven shader platform name used for native library filenames.
	FString ShaderPlatform;
	/// True when the game can open separate shader libraries.
	bool bSharedShaderCode = false;
	/// Whether normal decoding in the host shader uses DXT5 channel packing.
	bool bDxt5Normals = false;
	/// The active shader platform uses forward shading.
	bool bForwardShading = false;
	/// The current target supports virtual texture page streaming.
	bool bVirtualTexturing = false;
	/// Whether the host streams high resolution texture mips.
	bool bTextureStreaming = false;
	/// The renderer allows streaming of complete 2D array levels.
	bool bTextureArrayStreaming = false;
	/// The renderer allows streaming of volume texture levels.
	bool bVolumeTextureStreaming = false;
	/// Minimum number of texture mips kept resident by the host.
	int32 MinResidentTextureMips = 0;
};

/** @brief One fully built data span. Name references are still local to this
 * resource.
 */
struct FResourceArtifact
{
	/// Native serialization of this slot for the selected profile.
	TArray<uint8> Bytes;
	/// Plain names introduced during platform specialization.
	TArray<FString> Names;
	/// Name fixups with byte offsets relative to Bytes.
	TArray<FRelocation> Relocations;
	/// Contiguous external payloads in local offset order.
	TArray<uint8> Bulk;
	/// Positions in Bytes of int64 offsets relative to Bulk.
	TArray<int32> BulkOffsets;
};
} // namespace ModContent
