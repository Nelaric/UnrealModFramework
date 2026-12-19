// Copyright (c) 2026 Nelaric Contributors
/** @file ModPlatformProfile.cpp
 * @brief Reads ModContentBuilder runtime inputs on the game thread.
 */
#include "ModPlatformProfile.h"

#include "Audio/ModAudioBuilder.h"
#include "ContentStreaming.h"
#include "CoreGlobals.h"
#include "DataDrivenShaderPlatformInfo.h"
#include "DynamicRHI.h"
#include "Engine/Texture.h"
#include "GPUSkinPublicDefs.h"
#include "GPUSkinVertexFactory.h"
#include "HAL/IConsoleManager.h"
#include "Misc/CoreMisc.h"
#include "PhysicsEngine/PhysicsSettings.h"
#include "PixelFormat.h"
#include "RHI.h"
#include "RHIStrings.h"
#include "RenderUtils.h"
#include "ShaderCodeLibrary.h"
#include "Texture/ModRenderTargetBuilder.h"

namespace ModContent
{
namespace
{
int32 ReadProfileSetting(const TCHAR* Name, int32 EngineDefault)
{
	const IConsoleVariable* Setting = IConsoleManager::Get().FindConsoleVariable(Name);
	return Setting ? Setting->GetInt() : EngineDefault;
}

void CaptureMeshSettings(FModPlatformProfile& Profile)
{
#if PLATFORM_DESKTOP
	// The cooked readers consume the extra int32 based on the runtime
	// switch, even on a desktop running at a mobile feature level.
	Profile.bKeepMobileMinLOD = ReadProfileSetting(TEXT("r.StaticMesh.KeepMobileMinLODSettingOnDesktop"), 0) != 0;
	Profile.bKeepSkeletalMobileMinLOD =
	    ReadProfileSetting(TEXT("r.SkeletalMesh.KeepMobileMinLODSettingOnDesktop"), 0) != 0;
#endif
	// The native maximum already accounts for the project's per-platform
	// limit, 8/16-bit bone indices and the compatibility override.
	Profile.MaxSkinBones = FGPUBaseSkinVertexFactory::GetMaxGPUSkinBones();
	Profile.bUnlimitedBoneInfluences = FGPUBaseSkinVertexFactory::GetUnlimitedBoneInfluences();
	Profile.UnlimitedInfluencesThreshold =
	    ReadProfileSetting(TEXT("r.GPUSkin.UnlimitedBoneInfluencesThreshold"), EXTRA_BONE_INFLUENCES);
	Profile.RecomputeTangents = ReadProfileSetting(TEXT("r.SkinCache.RecomputeTangents"), 2);
}

void CaptureRenderSettings(FModPlatformProfile& Profile)
{
	if (IsRunningDedicatedServer())
	{
		Profile.RHI = TEXT("DedicatedServer");
		return;
	}
	if (!GIsRHIInitialized || !GDynamicRHI)
	{
		return;
	}

	Profile.RHI = GDynamicRHI->GetName();
	Profile.MaxTextureDimension = static_cast<int32>(GetMax2DTextureDimension());
	Profile.PixelFormats.Reserve(PF_MAX);
	for (const FPixelFormatInfo& Format : GPixelFormats)
	{
		if (Format.Supported && Format.UnrealFormat != PF_Unknown)
		{
			Profile.PixelFormats.Emplace(Format.Name);
		}
	}

	const EShaderPlatform ShaderPlatform = GMaxRHIShaderPlatform;
	if (ShaderPlatform >= SP_NumPlatforms || !FDataDrivenShaderPlatformInfo::IsValid(ShaderPlatform))
	{
		return;
	}
	Profile.ShaderPlatform = FDataDrivenShaderPlatformInfo::GetName(ShaderPlatform).ToString();
	Profile.ShaderFormat = LegacyShaderPlatformToShaderFormat(ShaderPlatform).ToString();
	GetFeatureLevelName(GMaxRHIFeatureLevel, Profile.FeatureLevel);
	Profile.bVirtualTexturing = UseVirtualTexturing(ShaderPlatform);

	// NullRHI supplies a real serialization format and texture extent but
	// has no GPU. RenderCore's ray tracing query is runtime-only.
	if (GUsingNullRHI || IsRunningCookCommandlet())
	{
		return;
	}
	// Capture the manager's decision after platform and command-line
	// overrides. A worker must not create or query the streaming manager.
	const FStreamingManagerCollection* Streaming = IStreamingManager::Get_Concurrent();
	Profile.bTextureStreaming = GRHISupportsTextureStreaming && Streaming && Streaming->IsTextureStreamingEnabled();
	if (Profile.bTextureStreaming)
	{
		Profile.MinResidentTextureMips = UTexture::GetStaticMinTextureResidentMipCount();
	}
	CaptureRenderTargetLimits(Profile);
	Profile.bRayTracing = IsRayTracingEnabled(ShaderPlatform);
	Profile.bDistanceFields = FDataDrivenShaderPlatformInfo::GetSupportsDistanceFields(ShaderPlatform);
	Profile.bLumen = DoesPlatformSupportLumenGI(ShaderPlatform);
	Profile.bNanite = UseNanite(ShaderPlatform);
}
} // namespace

FModPlatformProfile CapturePlatformProfile()
{
	check(IsInGameThread());
	FModPlatformProfile Profile;
	Profile.bSharedShaderCode = FShaderCodeLibrary::IsEnabled();
	Profile.bDxt5Normals = ReadProfileSetting(TEXT("Compat.UseDXT5NormalMaps"), 0) != 0;
	const UPhysicsSettings* Physics = UPhysicsSettings::Get();
	Profile.DefaultShapeComplexity = static_cast<uint8>(Physics->DefaultShapeComplexity.GetValue());
	Profile.bSupportUVFromHitResults = Physics->bSupportUVFromHitResults;
	CaptureMeshSettings(Profile);
	CaptureRenderSettings(Profile);
	CaptureAudioProfile(Profile);
	return Profile;
}
} // namespace ModContent
