// Copyright (c) 2026 Nelaric Contributors
/** @file ModTextureCompiler.cpp
 * @brief Extracts authored texture pixels without asking a platform cooker or the DDC for a cooked texture.
 * @details The editor's public image preprocessor applies color transforms and mip filters. The contract
 * permits only linear pixel planes and uncompressed scalar values in the portable stream.
 */
#include "ModTextureCompiler.h"

#include "Curves/CurveLinearColorAtlas.h"
#include "Engine/Texture2D.h"
#include "Engine/Texture2DArray.h"
#include "Engine/TextureCube.h"
#include "Engine/TextureCubeArray.h"
#include "Engine/TextureLODSettings.h"
#include "Engine/TextureLightProfile.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Engine/TextureRenderTarget2DArray.h"
#include "Engine/TextureRenderTargetCube.h"
#include "Engine/TextureRenderTargetVolume.h"
#include "Engine/VolumeTexture.h"
#include "EngineUtils.h"
#include "ImageCore.h"
#include "Interfaces/ITargetPlatform.h"
#include "Misc/ScopeExit.h"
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
static_assert(ERawImageFormat::RGBA16F == RGBA16FFormat && ERawImageFormat::RGBA32F == RGBA32FFormat);

// Both classes inherit the complete UTexture2D payload. Their extra
// fields, including the ordered curve references, are tagged properties.
bool IsLookup(const UTexture& Asset)
{
	const UClass* Class = Asset.GetClass();
	return Class == UTextureLightProfile::StaticClass() || Class == UCurveLinearColorAtlas::StaticClass();
}

bool ReadShape(UTexture& Asset, EShape& Shape)
{
	// Derived classes can append custom fields, so restrict this adapter to the native layouts it emits.
	const UClass* Class = Asset.GetClass();
	if (Class == UTexture2D::StaticClass() || IsLookup(Asset))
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

bool CheckSource(FTextureSource& Source)
{
	if (!Source.IsValid() || Source.GetNumLayers() != 1 || Source.GetNumBlocks() < 1 ||
	    Source.GetNumBlocks() > MaxVirtualBlocks || Source.GetFormat() <= TSF_Invalid || Source.GetFormat() >= TSF_MAX)
	{
		return false;
	}
	// GetMipData acquires the whole decompressed source in one operation.
	// Check all dimensions and the aggregate footprint before that allocation.
	int64 Remaining = ModContent::MaxSectionSize;
	TSet<FIntPoint> Cells;
	for (int32 Index = 0; Index < Source.GetNumBlocks(); ++Index)
	{
		FTextureSourceBlock Block;
		Source.GetBlock(Index, Block);
		const FIntPoint Position(Block.BlockX, Block.BlockY);
		if (Block.SizeX <= 0 || Block.SizeX > MaxEdge || Block.SizeY <= 0 || Block.SizeY > MaxEdge ||
		    Block.NumSlices <= 0 || Block.NumSlices > MaxSlices || Block.NumMips <= 0 || Block.NumMips > MaxLevels ||
		    (Source.GetNumBlocks() > 1 &&
		     (Block.BlockX < 0 || Block.BlockY < 0 || Block.BlockX >= MaxVirtualTiles ||
		      Block.BlockY >= MaxVirtualTiles || Block.NumSlices != 1 || Cells.Contains(Position))))
		{
			return false;
		}
		Cells.Add(Position);
		for (int32 Level = 0; Level < Block.NumMips; ++Level)
		{
			const int64 Size = Source.CalcMipSize(Index, 0, Level);
			if (Size <= 0 || Size > Remaining)
			{
				return false;
			}
			Remaining -= Size;
		}
	}
	return true;
}

bool ReadBlock(FTextureSource& Source, const FTextureSource::FMipData& Pixels, int32 Index, bool bAllLevels,
               TArray<FImage>& Mips)
{
	FTextureSourceBlock Block;
	Source.GetBlock(Index, Block);
	if (!Pixels.IsValid())
	{
		return false;
	}
	const int32 Levels = bAllLevels ? Block.NumMips : 1;
	int64 Remaining = ModContent::MaxSectionSize;
	for (int32 Level = 0; Level < Levels; ++Level)
	{
		FImageInfo Info;
		if (!Source.GetMipImageInfo(Info, Index, 0, Level) || !Info.IsImageInfoValid() ||
		    Info.GetImageSizeBytes() > Remaining)
		{
			return false;
		}
		FImage& Image = Mips.Emplace_GetRef();
		static_cast<FImageInfo&>(Image) = Info;
		if (!Pixels.GetMipData(Image.RawData, Index, 0, Level) || Image.RawData.Num() != Info.GetImageSizeBytes())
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
	// An IES import can carry TC_Default even though its photometric
	// samples are HDR. Preserve the floating-point range of both tables.
	if (IsLookup(Asset))
	{
		return Asset.CompressionSettings == TC_HDR_F32 ? ERawImageFormat::RGBA32F : ERawImageFormat::RGBA16F;
	}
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
	if (IsLookup(Asset))
	{
		return EUsage::Raw;
	}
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

	if (IsLookup(Asset))
	{
		// A coarser level would mix adjacent curves or angular samples.
		Settings.MipGenSettings = TMGS_NoMipmaps;
		return;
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
	Desc.Serialize(Ar);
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
	if (Desc.Blocks.Cells.IsEmpty())
	{
		Desc.Width = Mips[0].SizeX;
		Desc.Height = Mips[0].SizeY;
		Desc.Slices = Mips[0].NumSlicesWithDepth;
		Desc.Levels = Mips.Num();
	}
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
		Desc.bNoMips = Desc.TileSize && Asset.MipGenSettings == TMGS_NoMipmaps;
		Desc.bInheritLoad = Asset.MipLoadOptions == ETextureMipLoadOptions::Default;
		Desc.bStreamable = IsStreamable(Desc) && !Asset.NeverStream && Asset.LODGroup != TEXTUREGROUP_UI &&
		                   Asset.MipGenSettings != TMGS_NoMipmaps &&
		                   Asset.MipLoadOptions != ETextureMipLoadOptions::OnlyFirstMip &&
		                   Asset.GetArchetype() == Asset.GetClass()->GetDefaultObject();
	}
	if (!Desc.HasValidDimensions())
	{
		return false;
	}
	TArray<uint8>& Input = Slot.Input;
	FMemoryWriter Ar(Input, true);
	Desc.Serialize(Ar);
	if (Ar.IsError())
	{
		return false;
	}
	const int64 BytesPerPixel = ERawImageFormat::GetBytesPerPixel(RawLayout(Asset));
	int32 Index = 0;
	return Desc.VisitMips(
	           [&](int32 Width, int32 Height, int32 Planes)
	           {
		           if (!Mips.IsValidIndex(Index))
		           {
			           return false;
		           }
		           const auto& Mip = Mips[Index++];
		           if (Mip.SizeX != Width || Mip.SizeY != Height || Mip.NumSlicesWithDepth != Planes ||
		               Mip.RawData.Num() != BytesPerPixel * Width * Height * Planes ||
		               Mip.RawData.Num() > ModContent::MaxSectionSize - Input.Num())
		           {
			           return false;
		           }
		           Input.Append(Mip.RawData.GetData(), static_cast<int32>(Mip.RawData.Num()));
		           return true;
	           }) &&
	       Index == Mips.Num();
}

// Run UE's public image preprocessor without selecting a hardware codec.
// The results are raw pixel planes, never the editor's derived GPU data.
bool BuildPlanes(ITextureCompressorModule& Compressor, const UTexture& Asset, const FTextureBuildSettings& Settings,
                 TArray<FImage>& Sources, TArray<FImage>& Composite, TArray<FCompressedImage2D>& Mips)
{
	int32 Width, Height, Depth, Levels;
	if (Sources.IsEmpty() || Settings.ResizeDuringBuildX > MaxEdge || Settings.ResizeDuringBuildY > MaxEdge ||
	    !Settings.GetOutputMipInfo(Sources[0].SizeX, Sources[0].SizeY, Sources[0].NumSlices, Sources.Num(), Width,
	                               Height, Depth, Levels) ||
	    Width <= 0 || Height <= 0 || Depth <= 0 || Width > MaxEdge || Height > MaxEdge || Depth > MaxSlices ||
	    Levels <= 0 || Levels > MaxLevels ||
	    int64(ERawImageFormat::GetBytesPerPixel(RawLayout(Asset))) * Width * Height * Depth >
	        ModContent::MaxSectionSize)
	{
		return false;
	}
	uint32 Tail = 0, Extra = 0;
	return Compressor.BuildTexture(Sources, Composite, Settings, Asset.GetPathName(), Mips, Tail, Extra, nullptr) &&
	       Tail == 0 && Extra == 0 && !Mips.IsEmpty();
}

// Build a common image only after each cell has reached the resolution
// where the shorter dimension is a single page. Empty cells and padding
// are zero, as in the installed VT builder.
bool AppendSharedMips(ITextureCompressorModule& Compressor, const UTexture& Asset, FTextureBuildSettings Settings,
                      const FDescription& Desc, TArray<FCompressedImage2D>& Mips)
{
	const auto& Layout = Desc.Blocks;
	const auto Raw = RawLayout(Asset);
	const int32 Stride = ERawImageFormat::GetBytesPerPixel(Raw);
	const int32 Width = Desc.Width >> Layout.Join;
	const int32 Height = Desc.Height >> Layout.Join;
	const int64 Bytes = int64(Layout.TailWidth) * Layout.TailHeight * Stride;
	if (Bytes > ModContent::MaxSectionSize || Layout.TailView != Mips.Num())
	{
		return false;
	}

	TArray<FImage> Inputs;
	FImage& Atlas = Inputs.Emplace_GetRef(Layout.TailWidth, Layout.TailHeight, Raw,
	                                      Asset.SRGB ? EGammaSpace::sRGB : EGammaSpace::Linear);
	if (Atlas.RawData.Num() != Bytes)
	{
		return false;
	}
	FMemory::Memzero(Atlas.RawData.GetData(), Bytes);
	for (const auto& Cell : Layout.Cells)
	{
		const auto& Source = Mips[Cell.FirstView + Layout.Join - Cell.Bias];
		if (Source.SizeX != Width || Source.SizeY != Height || Source.RawData.Num() != int64(Width) * Height * Stride)
		{
			return false;
		}
		for (int32 Row = 0; Row < Height; ++Row)
		{
			const int64 Y = Layout.Row(Cell) * Height + Row;
			const int64 Offset = (Y * Layout.TailWidth + Cell.X * Width) * Stride;
			FMemory::Memcpy(Atlas.RawData.GetData() + Offset, Source.RawData.GetData() + Row * Width * Stride,
			                Width * Stride);
		}
	}

	Settings.MaxTextureResolution = FTextureBuildSettings::MaxTextureResolutionDefault;
	Settings.PowerOfTwoMode = ETexturePowerOfTwoSetting::None;
	Settings.ResizeDuringBuildX = 0;
	Settings.ResizeDuringBuildY = 0;
	Settings.CompositeTextureMode = CTM_Disabled;
	if (Settings.MipGenSettings == TMGS_LeaveExistingMips)
	{
		Settings.MipGenSettings = TMGS_SimpleAverage;
	}
	TArray<FImage> Empty;
	TArray<FCompressedImage2D> Tail;
	const int32 Count = Layout.Levels - Layout.Join;
	if (!BuildPlanes(Compressor, Asset, Settings, Inputs, Empty, Tail) || Tail.Num() < Count)
	{
		return false;
	}
	// Level zero was already stored as independent block mips.
	for (int32 Level = 1; Level < Count; ++Level)
	{
		Mips.Add(MoveTemp(Tail[Level]));
	}
	return true;
}

// UE expands very small cells before the image filter so that each has
// at least one physical tile. Preserve the aspect ratio and source gamma.
bool ScaleBlock(TArray<FImage>& Images, int32 Scale)
{
	if (Scale == 1)
	{
		return true;
	}
	for (auto& Image : Images)
	{
		if (Image.SizeX > MaxEdge / Scale || Image.SizeY > MaxEdge / Scale ||
		    Image.GetImageSizeBytes() > ModContent::MaxSectionSize / Scale / Scale)
		{
			return false;
		}
		const auto Gamma = Image.GammaSpace == EGammaSpace::Pow22 ? EGammaSpace::sRGB : Image.GammaSpace;
		FImage Scaled;
		FImageCore::ResizeImageAllocDest(Image, Scaled, Image.SizeX * Scale, Image.SizeY * Scale, Image.Format, Gamma);
		Image = MoveTemp(Scaled);
	}
	return true;
}

bool BuildBlocks(ITextureCompressorModule& Compressor, UTexture& Asset, UTexture* Normal,
                 const FTextureBuildSettings& Settings, FDescription& Desc, TArray<FCompressedImage2D>& Mips)
{
	FTextureSource& Source = Asset.Source;
	const FTextureSource::FMipData Pixels = Source.GetMipData(nullptr);
	TOptional<FTextureSource::FMipData> Normals;
	TMap<FIntPoint, int32> Indices;
	if (Normal)
	{
		if (Normal->Source.GetNumBlocks() != Source.GetNumBlocks())
		{
			return false;
		}
		Normals.Emplace(Normal->Source.GetMipData(nullptr));
		for (int32 I = 0; I < Normal->Source.GetNumBlocks(); ++I)
		{
			FTextureSourceBlock Block;
			Normal->Source.GetBlock(I, Block);
			Indices.Add(FIntPoint(Block.BlockX, Block.BlockY), I);
		}
	}

	auto& Layout = Desc.Blocks;
	Layout.MaxSize = FMath::Max(0, Asset.MaxTextureSize);
	int64 Remaining = ModContent::MaxSectionSize;
	for (int32 Index = 0; Index < Source.GetNumBlocks(); ++Index)
	{
		FTextureSourceBlock Block;
		Source.GetBlock(Index, Block);
		const int32* Matched = Normal ? Indices.Find(FIntPoint(Block.BlockX, Block.BlockY)) : nullptr;
		const auto ReadInputs = [&](bool bAllLevels, TArray<FImage>& SourceMips, TArray<FImage>& CompositeMips)
		{
			return ReadBlock(Source, Pixels, Index, bAllLevels, SourceMips) &&
			       (!Normal ||
			        (Matched && ReadBlock(Normal->Source, Normals.GetValue(), *Matched, false, CompositeMips)));
		};
		TArray<FImage> Inputs, Composite;
		if (!ReadInputs(Settings.MipGenSettings == TMGS_LeaveExistingMips, Inputs, Composite))
		{
			return false;
		}
		// Padding or resizing may already have made a small source tile-sized.
		int32 AdjustedWidth, AdjustedHeight, Slices, NumMips;
		if (!Settings.GetOutputMipInfo(Block.SizeX, Block.SizeY, 1, Inputs.Num(), AdjustedWidth, AdjustedHeight, Slices,
		                               NumMips) ||
		    AdjustedWidth <= 0 || AdjustedHeight <= 0 || AdjustedWidth > MaxEdge || AdjustedHeight > MaxEdge ||
		    Slices != 1 || NumMips < 1)
		{
			return false;
		}
		int32 Scale = 1;
		while (FMath::Min(AdjustedWidth, AdjustedHeight) * Scale < Desc.TileSize)
		{
			Scale *= 2;
		}
		// A physical texture can be smaller than a page. Preserve its
		// independently filtered chain only when VT has to enlarge it.
		if (!Index && (Scale > 1 || (Layout.MaxSize && Layout.MaxSize < Desc.TileSize)))
		{
			FTextureBuildSettings PrimarySettings = Settings;
			PrimarySettings.MaxTextureResolution =
			    Layout.MaxSize ? uint32(Layout.MaxSize) : FTextureBuildSettings::MaxTextureResolutionDefault;
			SetMipOptions(Asset, Desc.Shape, PrimarySettings);
			TArray<FImage> Primary, PrimaryComposite;
			if (!ReadInputs(PrimarySettings.MipGenSettings == TMGS_LeaveExistingMips, Primary, PrimaryComposite) ||
			    !BuildPlanes(Compressor, Asset, PrimarySettings, Primary, PrimaryComposite, Mips) ||
			    Mips.Num() > MaxLevels || Mips[0].SizeX > MaxEdge || Mips[0].SizeY > MaxEdge)
			{
				return false;
			}
			Layout.PrimaryWidth = uint16(Mips[0].SizeX);
			Layout.PrimaryHeight = uint16(Mips[0].SizeY);
			Layout.PrimaryLevels = uint8(Mips.Num());
			for (const auto& Mip : Mips)
			{
				Remaining -= Mip.RawData.Num();
			}
			if (Remaining < 0)
			{
				return false;
			}
		}
		TArray<FCompressedImage2D> Chain;
		if (!ScaleBlock(Inputs, Scale) || !ScaleBlock(Composite, Scale) ||
		    !BuildPlanes(Compressor, Asset, Settings, Inputs, Composite, Chain))
		{
			return false;
		}
		const int32 Width = Chain[0].SizeX, Height = Chain[0].SizeY;
		if (Width < Desc.TileSize || Height < Desc.TileSize || !FMath::IsPowerOfTwo(uint32(Width)) ||
		    !FMath::IsPowerOfTwo(uint32(Height)) || (int64(Desc.Width) * Height != int64(Desc.Height) * Width))
		{
			return false;
		}
		Desc.Width = FMath::Max(Desc.Width, Width);
		Desc.Height = FMath::Max(Desc.Height, Height);
		const int32 Count = Index == 0 && !Layout.PrimaryLevels
		                        ? 1 + int32(FMath::FloorLog2(uint32(FMath::Max(Width, Height))))
		                        : 1 + int32(FMath::FloorLog2(uint32(FMath::Min(Width, Height) / Desc.TileSize)));
		if (Chain.Num() < Count)
		{
			return false;
		}
		Layout.Cells.Add({uint16(Block.BlockX), uint16(Block.BlockY), 0, Mips.Num()});
		for (int32 Level = 0; Level < Count; ++Level)
		{
			Remaining -= Chain[Level].RawData.Num();
			if (Remaining < 0)
			{
				return false;
			}
			Mips.Add(MoveTemp(Chain[Level]));
		}
	}
	Desc.Levels = 1 + int32(FMath::FloorLog2(uint32(FMath::Max(Desc.Width, Desc.Height))));
	for (auto& Cell : Layout.Cells)
	{
		Cell.Bias = uint8(FMath::FloorLog2(uint32(Desc.Width / Mips[Cell.FirstView].SizeX)));
	}
	if (!Layout.Resolve(Desc.Width, Desc.Height, Desc.TileSize))
	{
		return false;
	}
	const int64 Stride = ERawImageFormat::GetBytesPerPixel(RawLayout(Asset));
	Remaining = ModContent::MaxSectionSize;
	if (!Desc.VisitMips(
	        [&](int32 Width, int32 Height, int32 Planes)
	        {
		        Remaining -= Stride * Width * Height * Planes;
		        return Remaining >= 0;
	        }))
	{
		return false;
	}
	return AppendSharedMips(Compressor, Asset, Settings, Desc, Mips);
}

bool PreparePlanes(UTexture& Asset, FDescription& Desc, ModContent::FResourceSlot& Slot)
{
	if (!CheckSource(Asset.Source))
	{
		return false;
	}
	if (Asset.Availability == ETextureAvailability::CPU)
	{
		TArray<FImage> Sources;
		return ReadBlock(Asset.Source, Asset.Source.GetMipData(nullptr), 0, false, Sources) &&
		       StoreCpuImage(Sources[0], Desc, Slot.Input);
	}

	UTexture* Normal = Asset.CompositeTextureMode != CTM_Disabled ? Asset.GetCompositeTexture() : nullptr;
	auto* Compressor = FModuleManager::LoadModulePtr<ITextureCompressorModule>(TEXT("TextureCompressor"));
	if (!Compressor || (Normal && !CheckSource(Normal->Source)))
	{
		return false;
	}
	FTextureBuildSettings Settings;
	SetColorOptions(Asset, Settings);
	SetMipOptions(Asset, Desc.Shape, Settings);
	Settings.TextureFormatName = FName(ERawImageFormat::GetName(RawLayout(Asset)));
	Settings.BaseTextureFormatName = Settings.TextureFormatName;
	if (Desc.TileSize)
	{
		Settings.MaxTextureResolution = FMath::Max(Settings.MaxTextureResolution, uint32(Desc.TileSize));
		// Virtual pages need a complete chain on every source block.
		for (int32 Index = 0; Index < Asset.Source.GetNumBlocks(); ++Index)
		{
			FTextureSourceBlock Block;
			Asset.Source.GetBlock(Index, Block);
			if (Settings.MipGenSettings == TMGS_NoMipmaps ||
			    (Settings.MipGenSettings == TMGS_LeaveExistingMips &&
			     (Block.NumMips != 1 + int32(FMath::FloorLog2(uint32(FMath::Max(Block.SizeX, Block.SizeY)))) ||
			      FMath::Min(Block.SizeX, Block.SizeY) < Desc.TileSize)))
			{
				Settings.MipGenSettings = TMGS_SimpleAverage;
			}
		}
	}
	TArray<FCompressedImage2D> Mips;
	if (Desc.TileSize && Asset.Source.GetNumBlocks() > 1)
	{
		return BuildBlocks(*Compressor, Asset, Normal, Settings, Desc, Mips) && StoreMipChain(Asset, Mips, Desc, Slot);
	}

	TArray<FImage> Sources, Composite;
	return ReadBlock(Asset.Source, Asset.Source.GetMipData(nullptr), 0,
	                 Settings.MipGenSettings == TMGS_LeaveExistingMips, Sources) &&
	       (!Normal || ReadBlock(Normal->Source, Normal->Source.GetMipData(nullptr), 0, false, Composite)) &&
	       BuildPlanes(*Compressor, Asset, Settings, Sources, Composite, Mips) &&
	       StoreMipChain(Asset, Mips, Desc, Slot);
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

	// Some installed light profiles inherit sRGB from UTexture2D. A
	// floating-point lookup has no sRGB view. Keep the tagged property
	// and pixel encoding in sync on the migrated copy during this save.
	const bool bLookup = TextureCompiler::IsLookup(*Asset) && !Asset->IsTemplate();
	const bool bOriginalSRGB = Asset->SRGB;
	ON_SCOPE_EXIT
	{
		if (bLookup)
		{
			Asset->SRGB = bOriginalSRGB;
		}
	};
	if (bLookup)
	{
		if (Asset->VirtualTextureStreaming || Asset->Availability != ETextureAvailability::GPU ||
		    Asset->Source.GetNumBlocks() != 1 || Asset->Source.GetNumSlices() != 1)
		{
			Error = TEXT("A light profile or curve atlas requires a single GPU lookup image: ") + Asset->GetPathName();
			return false;
		}
		Asset->SRGB = false;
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
