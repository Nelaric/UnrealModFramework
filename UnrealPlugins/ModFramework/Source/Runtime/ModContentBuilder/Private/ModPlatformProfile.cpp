// Copyright (c) 2026 Nelaric Contributors
/** @file ModPlatformProfile.cpp
 * @brief Reads ModContentBuilder runtime inputs on the game thread.
 */
#include "ModPlatformProfile.h"

#include "Audio/ModAudioBuilder.h"
#include "ContentStreaming.h"
#include "CoreGlobals.h"
#include "DataDrivenShaderPlatformInfo.h"
#include "DeviceProfiles/DeviceProfile.h"
#include "DeviceProfiles/DeviceProfileManager.h"
#include "DynamicRHI.h"
#include "Engine/RendererSettings.h"
#include "Engine/StreamableRenderAsset.h"
#include "Engine/Texture.h"
#include "Engine/TextureLODSettings.h"
#include "GPUSkinPublicDefs.h"
#include "GPUSkinVertexFactory.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformProperties.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/CoreMisc.h"
#include "Misc/Parse.h"
#include "ModStaticMeshFormat.h"
#include "PhysicsEngine/PhysicsSettings.h"
#include "PixelFormat.h"
#include "RHI.h"
#include "RHIStrings.h"
#include "RenderUtils.h"
#include "ShaderCodeLibrary.h"
#include "String/LexFromString.h"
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

#if !WITH_EDITOR
// Cooked FPerPlatform values drop their override maps. Recover the
// exact platform first, then its group, from the merged engine config.
FString RendererOverride(const TCHAR* Setting)
{
	FString Config;
	if (!GConfig || GEngineIni.IsEmpty() ||
	    !GConfig->GetString(TEXT("/Script/Engine.RendererSettings"), Setting, Config, GEngineIni))
	{
		return {};
	}
	const FString Platform(FPlatformProperties::IniPlatformName());
	const TCHAR* Group = PLATFORM_DESKTOP ? TEXT("Desktop") : TEXT("Mobile");
	FString Fallback;
	TArray<FString> Entries;
	Config.ParseIntoArray(Entries, TEXT("("), true);
	for (const FString& Entry : Entries)
	{
		FString Pair;
		FString Key;
		FString Value;
		if (!Entry.Split(TEXT(")"), &Pair, nullptr) || !Pair.Split(TEXT(","), &Key, &Value))
		{
			continue;
		}
		Key = Key.TrimStartAndEnd().TrimQuotes();
		if (Key.Equals(Platform, ESearchCase::IgnoreCase))
		{
			return Value.TrimStartAndEnd();
		}
		if (Key.Equals(Group, ESearchCase::IgnoreCase))
		{
			Fallback = Value.TrimStartAndEnd();
		}
	}
	return Fallback;
}
#endif

int32 DefaultSkinInfluenceLimit()
{
	int32 Limit = FGPUBaseSkinVertexFactory::GetBoneInfluenceLimitForAsset(0);
#if !WITH_EDITOR
	const FString Override = RendererOverride(TEXT("DefaultBoneInfluenceLimit"));
	int32 Value = 0;
	if (!Override.IsEmpty() && LexTryParseString(Value, *Override))
	{
		Limit = Value;
	}
#endif
	return Limit > 0 ? FMath::Min(Limit, int32(MAX_TOTAL_INFLUENCES)) : MAX_TOTAL_INFLUENCES;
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
	Profile.DefaultBoneInfluenceLimit = DefaultSkinInfluenceLimit();
	Profile.bUnlimitedBoneInfluences = FGPUBaseSkinVertexFactory::GetUnlimitedBoneInfluences();
	Profile.UnlimitedInfluencesThreshold =
	    ReadProfileSetting(TEXT("r.GPUSkin.UnlimitedBoneInfluencesThreshold"), EXTRA_BONE_INFLUENCES);
	Profile.RecomputeTangents = ReadProfileSetting(TEXT("r.SkinCache.RecomputeTangents"), 2);
}

bool StreamSkeletalMeshLodsByDefault()
{
	const FPerPlatformBool& Setting = GetDefault<URendererSettings>()->bStreamSkeletalMeshLODs;
#if WITH_EDITOR
	return Setting.GetValueForPlatform(FName(FPlatformProperties::IniPlatformName()));
#else
	const FString Override = RendererOverride(TEXT("bStreamSkeletalMeshLODs"));
	return Override.IsEmpty() ? Setting.GetValue() : Override.ToBool();
#endif
}

void CaptureStaticMeshStreaming(FModPlatformProfile& Profile, const FStreamingManagerCollection& Streaming)
{
	if (!Streaming.IsRenderAssetStreamingEnabled(EStreamableRenderAssetType::StaticMesh) || !GConfig ||
	    GEngineIni.IsEmpty())
	{
		return;
	}

	// Read the merged host settings. The editor that built the portable
	// asset can have a different set of platforms and LOD groups.
	const FConfigSection* Groups = GConfig->GetSection(TEXT("StaticMeshLODSettings"), false, GEngineIni);
	if (!Groups)
	{
		return;
	}

	Profile.bStaticMeshStreaming = true;
	for (const auto& Entry : *Groups)
	{
		const FString Settings = Entry.Value.GetValue();
		bool bSupported = false;
		int32 Count = 0;
		FParse::Bool(*Settings, TEXT("bSupportLODStreaming="), bSupported);
		FParse::Value(*Settings, TEXT("MaxNumStreamedLODs="), Count);
		// A disabled named group must not inherit an enabled None group.
		const int32 Limit = bSupported ? FMath::Clamp(Count, 0, StaticMeshIR::MaxLods - 1) : INDEX_NONE;
		Profile.StaticMeshStreamedLods.Add(Entry.Key.ToString().ToLower(), Limit);
	}
}

void CaptureTextureGroups(FModPlatformProfile& Profile)
{
	const UDeviceProfile* Device = UDeviceProfileManager::Get().GetActiveProfile();
	const UTextureLODSettings* Settings = Device ? Device->GetTextureLODSettings() : nullptr;
	if (!Settings)
	{
		return;
	}
	const int64 Global = ReadProfileSetting(TEXT("r.GlobalTextureLODBias"), 0);
	const int64 UI = ReadProfileSetting(TEXT("r.UITextureLODBias"), 0);
	const TArray<FString> Names = UTextureLODSettings::GetTextureGroupNames();
	for (int32 Index = 0; Index < Names.Num() && Settings->TextureLODGroups.IsValidIndex(Index); ++Index)
	{
		const FTextureLODGroup& Group = Settings->TextureLODGroups[Index];
		FTextureGroupSettings& Entry = Profile.TextureGroups.Add(Names[Index]);
		const int64 Extra = Global + (Index == TEXTUREGROUP_UI ? UI : 0);
		Entry.Bias = Extra + Group.LODBias;
		Entry.VirtualBias = Extra + Group.LODBias_VT;
		Entry.MinLod = FMath::CeilLogTwo(FMath::Max(1, Group.MinLODSize));
		Entry.MaxLod = FMath::CeilLogTwo(FMath::Max(1, Group.MaxLODSize));
		Entry.MaxVirtualLod = Group.MaxLODSize_VT > 0 ? static_cast<int32>(FMath::CeilLogTwo(Group.MaxLODSize_VT)) : 31;
		Entry.bNoMips = Group.MipGenSettings == TMGS_NoMipmaps;
		Entry.bOnlyFirst = Group.MipLoadOptions == ETextureMipLoadOptions::OnlyFirstMip;
	}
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

	CaptureTextureGroups(Profile);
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
	Profile.bForwardShading = IsForwardShadingEnabled(ShaderPlatform);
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
	if (Streaming && ReadProfileSetting(TEXT("r.MeshStreaming"), 0))
	{
		CaptureStaticMeshStreaming(Profile, *Streaming);
		Profile.bSkeletalMeshStreaming =
		    Streaming->IsRenderAssetStreamingEnabled(EStreamableRenderAssetType::SkeletalMesh);
		if (Profile.bSkeletalMeshStreaming)
		{
			Profile.bStreamSkeletalMeshLodsByDefault = StreamSkeletalMeshLodsByDefault();
		}
	}
	Profile.bTextureStreaming = GRHISupportsTextureStreaming && Streaming && Streaming->IsTextureStreamingEnabled();
	if (Profile.bTextureStreaming)
	{
		Profile.MinResidentTextureMips = UTexture::GetStaticMinTextureResidentMipCount();
		// The installed engine exposes these switches as console variables.
		// The corresponding global bools are not exported by the editor.
		Profile.bTextureArrayStreaming = ReadProfileSetting(TEXT("r.SupportsTexture2DArrayStreaming"), 1) != 0;
		Profile.bVolumeTextureStreaming = ReadProfileSetting(TEXT("r.SupportsVolumeTextureStreaming"), 1) != 0;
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
	// Read the effective UE values after the game has applied its device profile.
	Profile.bStripAnimationFrames = ReadProfileSetting(TEXT("a.StripFramesOnCompression"), 0) == 1;
	Profile.bStripOddAnimationFrames = ReadProfileSetting(TEXT("a.StripOddFramesWhenFrameStripping"), 0) == 1;
	CaptureMeshSettings(Profile);
	CaptureRenderSettings(Profile);
	CaptureAudioProfile(Profile);
	return Profile;
}
} // namespace ModContent
