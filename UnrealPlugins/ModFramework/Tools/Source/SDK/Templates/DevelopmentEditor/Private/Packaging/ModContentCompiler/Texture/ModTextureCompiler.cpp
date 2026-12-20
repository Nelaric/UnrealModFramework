// Copyright (c) 2026 Nelaric Contributors
/** @file ModTextureCompiler.cpp
 * @brief Extracts authored texture pixels without asking a platform cooker or the DDC for a cooked texture.
 * @details The editor's public image preprocessor applies color transforms and mip filters. The contract
 * permits only linear pixel planes and uncompressed scalar values in the portable stream.
 */
#include "ModTextureCompiler.h"

#include "Engine/Texture2D.h"
#include "Engine/Texture2DArray.h"
#include "Engine/TextureCube.h"
#include "Engine/TextureCubeArray.h"
#include "Engine/TextureLODSettings.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Engine/TextureRenderTarget2DArray.h"
#include "Engine/TextureRenderTargetCube.h"
#include "Engine/TextureRenderTargetVolume.h"
#include "Engine/VolumeTexture.h"
#include "EngineUtils.h"
#include "ImageCore.h"
#include "Interfaces/ITargetPlatform.h"
#include "Modules/ModuleManager.h"
#include "Serialization/MemoryWriter.h"
#include "Texture/ModTextureFormat.h"
#include "TextureCompressorModule.h"
#include "UObject/ReleaseObjectVersion.h"
#include "VT/VirtualTextureBuildSettings.h"

namespace Mod::Editor
{
namespace TextureCompiler
{
using namespace ModContent::Texture;

static_assert(ERawImageFormat::BGRA8 == BGRA8Format);

bool ReadShape(UTexture& Asset, EShape& Shape)
{
	// Derived classes can append custom fields, so restrict this adapter to the native layouts it emits.
	const UClass* Class = Asset.GetClass();
	if (Class == UTexture2D::StaticClass())
	{
		Shape = EShape::Plane;
		return !static_cast<UTexture2D&>(Asset).GetAllMipProvider();
	}
	if (Class == UTexture2DArray::StaticClass())
	{
		Shape = EShape::Array;
	}
	else if (Class == UTextureCube::StaticClass())
	{
		Shape = EShape::Cube;
	}
	else if (Class == UTextureCubeArray::StaticClass())
	{
		Shape = EShape::CubeArray;
	}
	else if (Class == UVolumeTexture::StaticClass())
	{
		Shape = EShape::Volume;
	}
	else
	{
		return false;
	}
	return true;
}

bool CollectMips(FTextureSource& Source, bool bAllLevels, TArray<FImage>& Mips)
{
	if (!Source.IsValid() || Source.GetNumLayers() != 1 || Source.GetNumBlocks() != 1 || Source.GetSizeX() > MaxEdge ||
	    Source.GetSizeY() > MaxEdge || Source.GetNumSlices() > MaxSlices || Source.GetNumMips() > MaxLevels ||
	    Source.GetFormat() <= TSF_Invalid || Source.GetFormat() >= TSF_MAX)
	{
		return false;
	}
	const int32 Levels = bAllLevels ? Source.GetNumMips() : 1;
	// Acquire the decompressed source once, even when all authored levels must be preserved.
	const FTextureSource::FMipData Pixels = Source.GetMipData(nullptr);
	if (!Pixels.IsValid())
	{
		return false;
	}
	int64 Remaining = ModContent::MaxSectionSize;
	for (int32 Level = 0; Level < Levels; ++Level)
	{
		FImageInfo Info;
		if (!Source.GetMipImageInfo(Info, 0, 0, Level) || !Info.IsImageInfoValid() ||
		    Info.GetImageSizeBytes() > Remaining)
		{
			return false;
		}
		FImage& Image = Mips.Emplace_GetRef();
		static_cast<FImageInfo&>(Image) = Info;
		if (!Pixels.GetMipData(Image.RawData, 0, 0, Level) || Image.RawData.Num() != Info.GetImageSizeBytes())
		{
			return false;
		}
		Remaining -= Image.RawData.Num();
	}
	return true;
}

// All selected intermediates are tightly packed pixels, including for authored BC and HDR assets.
ERawImageFormat::Type RawLayout(const UTexture& Asset)
{
	switch (Asset.CompressionSettings)
	{
	case TC_HDR:
	case TC_HDR_Compressed:
		return ERawImageFormat::RGBA16F;
	case TC_HDR_F32:
		return ERawImageFormat::RGBA32F;
	case TC_HalfFloat:
		return ERawImageFormat::R16F;
	case TC_SingleFloat:
		return ERawImageFormat::R32F;
	case TC_Grayscale:
	case TC_Displacementmap:
		if (Asset.SRGB)
		{
			return ERawImageFormat::BGRA8;
		}
		return Asset.Source.GetFormat() == TSF_G16 || Asset.Source.GetFormat() == TSF_RGBA16 ? ERawImageFormat::G16
		                                                                                     : ERawImageFormat::G8;
	case TC_DistanceFieldFont:
	case TC_Alpha:
		return ERawImageFormat::G8;
	default:
		return ERawImageFormat::BGRA8;
	}
}

EUsage UsageFor(const UTexture& Asset, const TArray<FCompressedImage2D>& Images)
{
	if (Asset.IsNormalMap())
	{
		return EUsage::Normal;
	}
	if (Asset.CompressionNone || Asset.IsUncompressed())
	{
		return EUsage::Raw;
	}
	if (Asset.CompressionSettings == TC_Alpha)
	{
		return EUsage::Scalar;
	}
	if (RawLayout(Asset) != ERawImageFormat::BGRA8)
	{
		return EUsage::Raw;
	}
	if (Asset.CompressionNoAlpha)
	{
		return EUsage::RGB;
	}
	if (Asset.CompressionForceAlpha)
	{
		return EUsage::RGBA;
	}
	for (const FCompressedImage2D& Mip : Images)
	{
		for (int64 Offset = 3; Offset < Mip.RawData.Num(); Offset += 4)
		{
			if (Mip.RawData[Offset] != 255)
			{
				return EUsage::RGBA;
			}
		}
	}
	return EUsage::RGB;
}

void SetColorOptions(const UTexture& Asset, FTextureBuildSettings& Settings)
{
	auto& Color = Settings.ColorAdjustment;
	Color.AdjustBrightness = Asset.AdjustBrightness;
	Color.AdjustBrightnessCurve = Asset.AdjustBrightnessCurve;
	Color.AdjustHue = Asset.AdjustHue;
	Color.AdjustMaxAlpha = Asset.AdjustMaxAlpha;
	Color.AdjustMinAlpha = Asset.AdjustMinAlpha;
	Color.AdjustRGBCurve = Asset.AdjustRGBCurve;
	Color.AdjustSaturation = Asset.AdjustSaturation;
	Color.AdjustVibrance = Asset.AdjustVibrance;
	Settings.bChromaKeyTexture = Asset.bChromaKeyTexture;
	Settings.ChromaKeyColor = Asset.ChromaKeyColor;
	Settings.ChromaKeyThreshold = Asset.ChromaKeyThreshold;
	Settings.bUseLegacyGamma = Asset.bUseLegacyGamma;
	Settings.bFlipGreenChannel = Asset.bFlipGreenChannel;
	Settings.bApplyYCoCgBlockScale = Asset.CompressionYCoCg;
	Settings.bHDRSource = Asset.HasHDRSource();
	Settings.bSRGB = Asset.SRGB;
	Settings.bReplicateAlpha =
	    Asset.CompressionSettings == TC_Displacementmap || Asset.CompressionSettings == TC_DistanceFieldFont;
	Settings.bReplicateRed = Asset.CompressionSettings == TC_Grayscale || Asset.CompressionSettings == TC_Alpha;
	Settings.bComputeBokehAlpha = Asset.LODGroup == TEXTUREGROUP_Bokeh;

	const auto& Source = Asset.SourceColorSettings;
	Settings.SourceEncodingOverride = static_cast<uint8>(Source.EncodingOverride);
	Settings.bHasColorSpaceDefinition = Source.ColorSpace != ETextureColorSpace::TCS_None;
	Settings.ChromaticAdaptationMethod = static_cast<uint8>(Source.ChromaticAdaptationMethod);
	Settings.RedChromaticityCoordinate = FVector2f(Source.RedChromaticityCoordinate);
	Settings.GreenChromaticityCoordinate = FVector2f(Source.GreenChromaticityCoordinate);
	Settings.BlueChromaticityCoordinate = FVector2f(Source.BlueChromaticityCoordinate);
	Settings.WhiteChromaticityCoordinate = FVector2f(Source.WhiteChromaticityCoordinate);
}

void SetMipOptions(const UTexture& Asset, EShape Shape, FTextureBuildSettings& Settings)
{
	Settings.bVolume = Shape == EShape::Volume;
	Settings.bCubemap = Shape == EShape::Cube || Shape == EShape::CubeArray;
	Settings.bTextureArray = Shape == EShape::Array || Shape == EShape::CubeArray;
	Settings.bLongLatSource = Settings.bCubemap && Asset.Source.IsLongLatCubemap();
	Settings.bUseNewMipFilter = Asset.bUseNewMipFilter;
	Settings.bPreserveBorder = Asset.bPreserveBorder;
	Settings.bNormalizeNormals = Asset.IsNormalMap() && Asset.bNormalizeNormals;
	Settings.bDoScaleMipsForAlphaCoverage =
	    Asset.bDoScaleMipsForAlphaCoverage && Asset.AlphaCoverageThresholds != FVector4(0, 0, 0, 0);
	Settings.AlphaCoverageThresholds = FVector4f(Asset.AlphaCoverageThresholds);
	Settings.PowerOfTwoMode = Asset.PowerOfTwoMode;
	Settings.PaddingColor = Asset.PaddingColor;
	Settings.bPadWithBorderColor = Asset.bPadWithBorderColor;
	Settings.ResizeDuringBuildX = Asset.ResizeDuringBuildX;
	Settings.ResizeDuringBuildY = Asset.ResizeDuringBuildY;
	Settings.CompositeTextureMode = Asset.CompositeTextureMode;
	Settings.CompositePower = Asset.CompositePower;
	if (Asset.MaxTextureSize > 0)
	{
		Settings.MaxTextureResolution = Asset.MaxTextureSize;
	}
	if (const UTexture2D* Texture2D = Cast<UTexture2D>(&Asset))
	{
		Settings.TextureAddressModeX = Texture2D->AddressX;
		Settings.TextureAddressModeY = Texture2D->AddressY;
	}

	// A from-group texture retains a full pyramid for the player's device profile. Explicit per-asset
	// sharpening and authored mip chains are independent of which machine produced the archive.
	if (Asset.MipGenSettings != TMGS_FromTextureGroup)
	{
		bool bAverage, bNoColorShift, bBlack;
		TextureMipGenSettings Mode;
		GetDefault<UTextureLODSettings>()->GetMipGenSettings(
		    Asset, Mode, Settings.MipSharpening, Settings.SharpenMipKernelSize, bAverage, bNoColorShift, bBlack);
		Settings.MipGenSettings = Mode;
		Settings.bDownsampleWithAverage = bAverage;
		Settings.bSharpenWithoutColorShift = bNoColorShift;
		Settings.bBorderColorBlack = bBlack;
	}
}

bool StoreCpuImage(const FImage& Image, FDescription& Desc, TArray<uint8>& Input)
{
	Desc.Width = Image.SizeX;
	Desc.Height = Image.SizeY;
	Desc.Levels = 1;
	Desc.Format = static_cast<uint8>(Image.Format);
	Desc.Gamma = static_cast<uint8>(Image.GammaSpace);
	Desc.Usage = EUsage::CPU;
	FMemoryWriter Ar(Input, true);
	Desc.Serialize(Ar, ResidentVersion);
	if (Desc.Shape != EShape::Plane || !Desc.HasValidDimensions() ||
	    Image.RawData.Num() > ModContent::MaxSectionSize - Ar.Tell())
	{
		return false;
	}
	Input.Append(Image.RawData.GetData(), static_cast<int32>(Image.RawData.Num()));
	return !Ar.IsError();
}

bool StoreMipChain(const UTexture& Asset, const TArray<FCompressedImage2D>& Mips, FDescription& Desc,
                   ModContent::FResourceSlot& Slot)
{
	if (Mips.IsEmpty())
	{
		return false;
	}
	Desc.Width = Mips[0].SizeX;
	Desc.Height = Mips[0].SizeY;
	Desc.Slices = Mips[0].NumSlicesWithDepth;
	Desc.Levels = Mips.Num();
	Desc.Usage = UsageFor(Asset, Mips);
	Desc.Format = static_cast<uint8>(RawLayout(Asset));
	Desc.Gamma = static_cast<uint8>(Asset.SRGB ? EGammaSpace::sRGB : EGammaSpace::Linear);
	Desc.bHighQuality = Asset.CompressionSettings == TC_BC7 && IsHighQualityColor(Desc);
	if (Desc.Levels > 1)
	{
		const TArray<FString> Groups = UTextureLODSettings::GetTextureGroupNames();
		if (!Groups.IsValidIndex(Asset.LODGroup))
		{
			return false;
		}
		// A negative asset bias can compensate for a positive bias on
		// the player's device. Preserve both the sign and the full chain.
		Desc.Group = Groups[Asset.LODGroup];
		Desc.LodBias = Asset.LODBias;
		Desc.bInheritMips = Asset.MipGenSettings == TMGS_FromTextureGroup;
		Desc.bInheritLoad = Asset.MipLoadOptions == ETextureMipLoadOptions::Default;
		Desc.bStreamable = IsStreamable(Desc) && !Asset.NeverStream && Asset.LODGroup != TEXTUREGROUP_UI &&
		                   Asset.MipGenSettings != TMGS_NoMipmaps &&
		                   Asset.MipLoadOptions != ETextureMipLoadOptions::OnlyFirstMip &&
		                   Asset.GetArchetype() == Asset.GetClass()->GetDefaultObject();
		Slot.Version = Desc.bStreamable && Desc.Layout().IsLayered() ? LayeredStreamableVersion : ProfileVersion;
	}
	else
	{
		Slot.Version = Desc.bHighQuality ? HighQualityVersion : ResidentVersion;
	}
	if (!Desc.HasValidDimensions())
	{
		return false;
	}
	TArray<uint8>& Input = Slot.Input;
	FMemoryWriter Ar(Input, true);
	Desc.Serialize(Ar, Slot.Version);
	if (Ar.IsError())
	{
		return false;
	}
	const int64 BytesPerPixel = ERawImageFormat::GetBytesPerPixel(RawLayout(Asset));
	for (int32 Level = 0; Level < Mips.Num(); ++Level)
	{
		const FCompressedImage2D& Mip = Mips[Level];
		const int32 Width = FMath::Max(1, Desc.Width >> Level);
		const int32 Height = FMath::Max(1, Desc.Height >> Level);
		const int32 Planes = Desc.PlaneCount(Level);
		if (Mip.SizeX != Width || Mip.SizeY != Height || Mip.NumSlicesWithDepth != Planes ||
		    Mip.RawData.Num() != BytesPerPixel * Width * Height * Planes ||
		    Mip.RawData.Num() > ModContent::MaxSectionSize - Input.Num())
		{
			return false;
		}
		Input.Append(Mip.RawData.GetData(), static_cast<int32>(Mip.RawData.Num()));
	}
	return !Ar.IsError();
}

bool PreparePlanes(UTexture& Asset, FDescription& Desc, ModContent::FResourceSlot& Slot)
{
	const bool bCpu = Asset.Availability == ETextureAvailability::CPU;
	TArray<FImage> Sources;
	if (!CollectMips(Asset.Source, !bCpu && Asset.MipGenSettings == TMGS_LeaveExistingMips, Sources))
	{
		return false;
	}
	if (bCpu)
	{
		Slot.Version = ResidentVersion;
		return StoreCpuImage(Sources[0], Desc, Slot.Input);
	}
	TArray<FImage> Composite;
	if (UTexture* Normal = Asset.GetCompositeTexture(); Normal && Asset.CompositeTextureMode != CTM_Disabled)
	{
		if (!CollectMips(Normal->Source, false, Composite))
		{
			return false;
		}
	}

	FTextureBuildSettings Settings;
	SetColorOptions(Asset, Settings);
	SetMipOptions(Asset, Desc.Shape, Settings);
	Settings.TextureFormatName = FName(ERawImageFormat::GetName(RawLayout(Asset)));
	Settings.BaseTextureFormatName = Settings.TextureFormatName;
	int32 Width, Height, Depth, Levels;
	if (Settings.ResizeDuringBuildX > MaxEdge || Settings.ResizeDuringBuildY > MaxEdge ||
	    !Settings.GetOutputMipInfo(Sources[0].SizeX, Sources[0].SizeY, Sources[0].NumSlices, Sources.Num(), Width,
	                               Height, Depth, Levels) ||
	    Width <= 0 || Height <= 0 || Depth <= 0 || Width > MaxEdge || Height > MaxEdge || Depth > MaxSlices ||
	    Levels <= 0 || Levels > MaxLevels ||
	    int64(ERawImageFormat::GetBytesPerPixel(RawLayout(Asset))) * Width * Height * Depth >
	        ModContent::MaxSectionSize)
	{
		return false;
	}

	// BuildTexture performs color management and generates uncompressed mip samples. Never ask
	// for a GPU codec or a derived key and never inspect the editor's cached platform data.
	auto* Compressor = FModuleManager::LoadModulePtr<ITextureCompressorModule>(TEXT("TextureCompressor"));
	uint32 Tail = 0;
	uint32 Extra = 0;
	TArray<FCompressedImage2D> Mips;
	return Compressor &&
	       Compressor->BuildTexture(Sources, Composite, Settings, Asset.GetPathName(), Mips, Tail, Extra, nullptr) &&
	       Tail == 0 && Extra == 0 && StoreMipChain(Asset, Mips, Desc, Slot);
}
} // namespace TextureCompiler

bool CompileTexture(UObject& Object, FArchive& Properties, TFunctionRef<bool(ModContent::FResourceSlot&&)> AddResource,
                    FString& Error)
{
	using namespace ModContent::Texture;
	UTexture* Asset = Cast<UTexture>(&Object);
	if (!Asset || !Properties.IsCooking() || !Properties.IsFilterEditorOnly() || !Properties.CookingTarget() ||
	    Properties.CookingTarget()->HasEditorOnlyData())
	{
		Error = TEXT("Missing game serialization context for ") + Object.GetPathName();
		return false;
	}

	// Media textures and render targets create their own surfaces on
	// load. Their serializers write the tagged description and texture
	// strip flags, with no source image or cooked mip chain. Identify
	// the exact MediaAssets class without loading it as an SDK dependency.
	const UClass* Type = Asset->GetClass();
	const bool bMedia =
	    Type->HasAnyClassFlags(CLASS_Native) && Type->GetPathName() == TEXT("/Script/MediaAssets.MediaTexture");
	if (bMedia || Type == UTextureRenderTarget2D::StaticClass() || Type == UTextureRenderTargetCube::StaticClass() ||
	    Type == UTextureRenderTarget2DArray::StaticClass() || Type == UTextureRenderTargetVolume::StaticClass())
	{
		Object.Serialize(Properties);
		if (Properties.IsError())
		{
			Error = TEXT("Cannot serialize the dynamic texture description for ") + Object.GetPathName();
			return false;
		}
		return true;
	}

	FDescription Desc;
	if (!TextureCompiler::ReadShape(*Asset, Desc.Shape))
	{
		Error = TEXT("Incompatible texture object or property schema for ") + Object.GetPathName();
		return false;
	}

	if (Desc.Shape == EShape::Cube)
	{
		Properties.UsingCustomVersion(FReleaseObjectVersion::GUID);
	}
	Asset->UTexture::Serialize(Properties);
	FStripDataFlags TextureFlags(Properties);
	bool bCooked = true;
	Properties << bCooked;
	if (Desc.Shape == EShape::Plane)
	{
		bool bIncludePixels = true;
		Properties << bIncludePixels;
	}
	if (Properties.IsError() || Asset->IsTemplate())
	{
		return !Properties.IsError();
	}

	ModContent::FResourceSlot Slot;
	Slot.Kind = TEXT("Texture");
	if (Asset->VirtualTextureStreaming)
	{
		const UTexture2D* Texture2D = Cast<UTexture2D>(Asset);
		if (!Texture2D || Asset->Availability == ETextureAvailability::CPU)
		{
			Error = TEXT("Virtual texture data requires a two-dimensional GPU texture.");
			return false;
		}
		FVirtualTextureBuildSettings Tiles;
		Asset->GetVirtualTextureBuildSettings(Tiles);
		if (Tiles.TileSize < 16 || Tiles.TileSize > 1024 || Tiles.TileBorderSize > 8)
		{
			Error = TEXT("The source virtual texture has an unrepresentable tile or border size.");
			return false;
		}
		Desc.TileSize = static_cast<uint16>(Tiles.TileSize);
		Desc.Border = static_cast<uint8>(Tiles.TileBorderSize);
		Desc.AddressX = Texture2D->AddressX;
		Desc.AddressY = Texture2D->AddressY;
	}
	if (!TextureCompiler::PreparePlanes(*Asset, Desc, Slot))
	{
		Error = TEXT("Unsupported or invalid texture source and mip settings for ") + Asset->GetPathName();
		return false;
	}
	if (!AddResource(MoveTemp(Slot)))
	{
		return false;
	}
	FName End = NAME_None;
	Properties << End;
	return !Properties.IsError();
}
} // namespace Mod::Editor
