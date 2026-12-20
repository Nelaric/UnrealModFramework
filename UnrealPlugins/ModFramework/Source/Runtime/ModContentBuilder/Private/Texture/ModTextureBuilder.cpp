// Copyright (c) 2026 Nelaric Contributors
/** @file ModTextureBuilder.cpp
 * @brief Encodes a UE 5.6 texture platform stream from a portable pyramid on
 * the preparation worker.
 * @details Pixel formats and mip residency use captured host capabilities.
 * The package writer rebases external mip offsets. The native loader
 * resolves the positions of inline pixels.
 */
#include "ModTextureBuilder.h"

#include "ImageCore.h"
#include "ImageCoreUtils.h"
#include "ModExternalBulk.h"
#include "ModRenderTargetBuilder.h"
#include "ModTextureBlocks.h"
#include "ModTexturePixels.h"
#include "ModVirtualTexture.h"
#include "PixelFormat.h"
#include "Serialization/BulkData.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"
#include "Texture/ModTextureFormat.h"

namespace ModContent
{
namespace Texture
{
static_assert(ERawImageFormat::BGRA8 == BGRA8Format);

bool IsPixelLayoutValid(const FDescription& Desc)
{
	if (!Desc.HasValidDimensions() || (Desc.bHighQuality && !IsHighQualityColor(Desc)) ||
	    (Desc.bStreamable && !IsStreamable(Desc)) || Desc.Format >= ERawImageFormat::MAX ||
	    Desc.Gamma >= static_cast<uint8>(EGammaSpace::Invalid))
	{
		return false;
	}
	if (Desc.Usage == EUsage::CPU)
	{
		return Desc.Shape == EShape::Plane && Desc.Levels == 1;
	}
	if (Desc.Format != ERawImageFormat::BGRA8 && Desc.Gamma != static_cast<uint8>(EGammaSpace::Linear))
	{
		return false;
	}
	switch (Desc.Usage)
	{
	case EUsage::Raw:
		return Desc.Format != ERawImageFormat::BGRE8 && Desc.Format != ERawImageFormat::RGBA16;
	case EUsage::Normal:
		return Desc.Format == ERawImageFormat::BGRA8 && Desc.Gamma == static_cast<uint8>(EGammaSpace::Linear);
	case EUsage::RGB:
	case EUsage::RGBA:
		return Desc.Format == ERawImageFormat::BGRA8;
	case EUsage::Scalar:
		return Desc.Format == ERawImageFormat::G8;
	default:
		return false;
	}
}

bool ReadPlanes(const FResourceSlot& Slot, FDescription& Desc, FMips& Mips)
{
	if (!Slot.Dependencies.IsEmpty() || Slot.Input.IsEmpty() || Slot.Input.Num() > MaxSectionSize)
	{
		return false;
	}
	FMemoryReaderView Reader(MakeMemoryView(Slot.Input));
	Desc.Serialize(Reader);
	if (Reader.IsError() || !IsPixelLayoutValid(Desc))
	{
		return false;
	}
	int32 Cursor = static_cast<int32>(Reader.Tell());
	const int64 Stride = ERawImageFormat::GetBytesPerPixel(static_cast<ERawImageFormat::Type>(Desc.Format));
	return Desc.VisitMips(
	           [&](int32 Width, int32 Height, int32 Planes)
	           {
		           const int64 Size = Stride * Width * Height * Planes;
		           if (Size <= 0 || Size > Slot.Input.Num() - Cursor)
		           {
			           return false;
		           }
		           Mips.Add({Width, Height, Planes,
		                     TConstArrayView<uint8>(Slot.Input.GetData() + Cursor, static_cast<int32>(Size))});
		           Cursor += static_cast<int32>(Size);
		           return true;
	           }) &&
	       Cursor == Slot.Input.Num();
}

bool Supports(const FModPlatformProfile& Profile, const FDescription& Desc, int32 First, EPixelFormat Format)
{
	if (!Profile.PixelFormats.Contains(GPixelFormats[Format].Name))
	{
		return false;
	}
	if (!Desc.Layout().IsLayered())
	{
		return true;
	}

	using EFlags = EPixelFormatCapabilities;
	EFlags Required = EFlags::TextureSample;
	Required |= Desc.Shape == EShape::Volume ? EFlags::Texture3D : EFlags::Texture2D;
	if (Desc.Levels - First > 1)
	{
		Required |= EFlags::TextureMipmaps;
	}
	return Profile.RenderTargets && EnumHasAllFlags(Profile.RenderTargets->Flags[Format], Required);
}

EPixelFormat SelectFormat(const FDescription& Desc, int32 First, const FModPlatformProfile& Profile)
{
	const bool bHighQuality = Desc.bHighQuality;
	const int32 Width = FMath::Max(1, Desc.Width >> First);
	const int32 Height = FMath::Max(1, Desc.Height >> First);
	if (Desc.Usage != EUsage::CPU)
	{
		switch (Desc.Format)
		{
		case ERawImageFormat::G8:
			if (Desc.Usage == EUsage::Scalar && Desc.Shape != EShape::Volume &&
			    (Desc.TileSize || ((Width | Height) & 3) == 0) && Supports(Profile, Desc, First, PF_BC4))
			{
				return PF_BC4;
			}
			if (Supports(Profile, Desc, First, PF_G8))
			{
				return PF_G8;
			}
			break;
		case ERawImageFormat::G16:
			return PF_G16;
		case ERawImageFormat::RGBA16F:
			return PF_FloatRGBA;
		case ERawImageFormat::RGBA32F:
			return PF_A32B32G32R32F;
		case ERawImageFormat::R16F:
			return PF_R16F;
		case ERawImageFormat::R32F:
			return PF_R32_FLOAT;
		default:
			break;
		}
	}

	// For VT only physical tile alignment matters. Ordinary resources also need an aligned top mip.
	if ((Desc.TileSize || ((Width | Height) & 3) == 0) && Desc.Shape != EShape::Volume)
	{
		if (Desc.Usage == EUsage::Normal)
		{
			if (Profile.bDxt5Normals && Supports(Profile, Desc, First, PF_DXT5))
			{
				return PF_DXT5;
			}
			const bool bMobile = Profile.Platform == TEXT("IOS") || Profile.Platform == TEXT("Android");
			if (!bMobile && !Profile.bDxt5Normals && Supports(Profile, Desc, First, PF_BC5))
			{
				return PF_BC5;
			}
			if (Supports(Profile, Desc, First, PF_ASTC_4x4))
			{
				return PF_ASTC_4x4;
			}
		}
		if (Desc.Usage == EUsage::RGB || Desc.Usage == EUsage::RGBA)
		{
			// Prefer high precision blocks where the running RHI supports
			// them. All other devices consume the same original pixels.
			if (bHighQuality && Supports(Profile, Desc, First, PF_BC7))
			{
				return PF_BC7;
			}
			const EPixelFormat Dxt = Desc.Usage == EUsage::RGBA ? PF_DXT5 : PF_DXT1;
			const EPixelFormat Etc = Desc.Usage == EUsage::RGBA ? PF_ETC2_RGBA : PF_ETC2_RGB;
			for (EPixelFormat Candidate : {bHighQuality ? PF_ASTC_4x4 : Dxt, bHighQuality ? Dxt : PF_ASTC_4x4, Etc})
			{
				if (Supports(Profile, Desc, First, Candidate))
				{
					return Candidate;
				}
			}
		}
	}
	return Supports(Profile, Desc, First, PF_B8G8R8A8) ? PF_B8G8R8A8 : PF_R8G8B8A8;
}

int64 EncodedSize(EPixelFormat Format, const FMipView& Mip)
{
	const FPixelFormatInfo& Info = GPixelFormats[Format];
	const int64 Columns = FMath::DivideAndRoundUp(Mip.Width, static_cast<int32>(Info.BlockSizeX));
	const int32 Rows = FMath::DivideAndRoundUp(Mip.Height, static_cast<int32>(Info.BlockSizeY));
	return Columns * Rows * Mip.Planes * Info.BlockBytes;
}

void WritePixels(FArchive& Writer, const FMipView& Mip, EPixelFormat Format, const FDescription& Desc,
                 bool bDxt5Normals)
{
	const int32 Size = static_cast<int32>(EncodedSize(Format, Mip));
	if (GPixelFormats[Format].BlockSizeX == 4)
	{
		TArray<uint8> Encoded;
		Encoded.SetNumUninitialized(Size);
		EncodeBlocks(Format, Mip.Width, Mip.Height, Mip.Planes, Mip.Bytes, Desc.Usage, bDxt5Normals, Encoded);
		Writer.Serialize(Encoded.GetData(), Size);
	}
	else if (Desc.Usage != EUsage::CPU && Desc.Format == ERawImageFormat::G8 &&
	         (Format == PF_B8G8R8A8 || Format == PF_R8G8B8A8))
	{
		// Replicate a single luminance component when the device lacks a filterable G8 format.
		TArray<uint8> Pixels;
		Pixels.SetNumUninitialized(Size);
		for (int32 I = 0; I < Mip.Bytes.Num(); ++I)
		{
			Pixels[I * 4] = Pixels[I * 4 + 1] = Pixels[I * 4 + 2] = Mip.Bytes[I];
			Pixels[I * 4 + 3] = 255;
		}
		Writer.Serialize(Pixels.GetData(), Size);
	}
	else if (Format == PF_R8G8B8A8 || Desc.Usage == EUsage::Normal)
	{
		TArray<uint8> Pixels(Mip.Bytes);
		for (int32 I = 0; I < Size; I += 4)
		{
			if (Desc.Usage == EUsage::Normal)
			{
				// RG and mobile luminance/alpha samplers may share the same Mod. Preserve RG and
				// make the shader's alternate coordinate available in alpha.
				Pixels[I + 3] = Pixels[I + (bDxt5Normals ? 2 : 1)];
			}
			if (Format == PF_R8G8B8A8)
			{
				Swap(Pixels[I], Pixels[I + 2]);
			}
		}
		Writer.Serialize(Pixels.GetData(), Size);
	}
	else
	{
		Writer.Serialize(const_cast<uint8*>(Mip.Bytes.GetData()), Size);
	}
}

// Cooked platforms skip group bias in UTextureLODSettings because
// the cooker normally strips those mips before the native reader runs.
bool SelectDeviceMips(const FModPlatformProfile& Profile, FDescription& Desc, int32& First, bool& bSingleLevel,
                      FString& Error)
{
	if (Desc.Levels == 1)
	{
		First = 0;
		return true;
	}
	const FTextureGroupSettings* Group = Profile.TextureGroups.Find(Desc.Group);
	if (!Group)
	{
		Error = TEXT("Unknown texture group in this device profile: ") + Desc.Group;
		return false;
	}
	const bool bVirtual = Desc.TileSize != 0 && Profile.bVirtualTexturing;
	if (!bVirtual && (Desc.bNoMips || (Desc.bInheritMips && Group->bNoMips)))
	{
		// Pick the largest fitting image before discarding the rest.
		// A volume may fit in X and Y but still be too deep.
		bSingleLevel = true;
		First = 0;
		Desc.bStreamable = false;
		return true;
	}
	if (Desc.bInheritLoad && Group->bOnlyFirst)
	{
		Desc.bStreamable = false;
	}

	// UE computes the bias against the logical canvas, even if most
	// cells are empty. The asset limit applies before the group limits.
	int32 Width = Desc.Width * Desc.Blocks.Columns;
	int32 Height = Desc.Height * Desc.Blocks.Rows;
	if (Desc.Blocks.MaxSize > 0)
	{
		Width = FMath::Min(Width, Desc.Blocks.MaxSize);
		Height = FMath::Min(Height, Desc.Blocks.MaxSize);
	}
	const int32 MaxLod = FImageCoreUtils::GetMipCountFromDimensions(Width, Height, 0, false) - 1;
	const int64 Bias = (bVirtual ? Group->VirtualBias : Group->Bias) + Desc.LodBias;
	const int32 Min = bVirtual ? 0 : Group->MinLod;
	const int32 Max = bVirtual ? Group->MaxVirtualLod : Group->MaxLod;
	const int64 Wanted = FMath::Clamp<int64>(MaxLod - Bias, Min, Max);
	const int32 Count = Desc.Blocks.Cells.IsEmpty() ? Desc.Levels : Desc.Blocks.Levels;
	First = FMath::Clamp(MaxLod - static_cast<int32>(Wanted), 0, Count - 1);
	if (bVirtual && Desc.Blocks.Cells.IsEmpty())
	{
		// A rectangular single block stops supplying pages once its
		// shorter edge ends. Retain at least that last populated level.
		First = FMath::Min(First, int32(FMath::CeilLogTwo(uint32(FMath::Min(Width, Height)))));
	}
	return true;
}

/// The native writer and the cache key must agree on every selected mip.
struct FResolvedMips
{
	int32 First = 0;
	int32 FirstInline = 0;
	EPixelFormat Format = PF_Unknown;
};

bool ResolveMips(const FModPlatformProfile& Profile, FDescription& Desc, FResolvedMips& Out, FString& Error)
{
	// UE cooks only the first source block on targets without VT.
	if (!Profile.bVirtualTexturing)
	{
		if (!Desc.Blocks.Cells.IsEmpty())
		{
			const int32 Bias = Desc.Blocks.Cells[0].Bias;
			const bool bSeparate = Desc.Blocks.PrimaryLevels > 0;
			Desc.Width = bSeparate ? Desc.Blocks.PrimaryWidth : Desc.Width >> Bias;
			Desc.Height = bSeparate ? Desc.Blocks.PrimaryHeight : Desc.Height >> Bias;
			Desc.Levels = bSeparate ? Desc.Blocks.PrimaryLevels : Desc.Levels - Bias;
			Desc.Blocks = {};
		}
		Desc.TileSize = 0;
		Desc.Border = 0;
		Desc.AddressX = 0;
		Desc.AddressY = 0;
	}
	bool bSingleLevel = false;
	if (!SelectDeviceMips(Profile, Desc, Out.First, bSingleLevel, Error))
	{
		return false;
	}

	const FMipLayout Layout = Desc.Layout();
	int32 Limit = Profile.MaxTextureDimension > 0 ? Profile.MaxTextureDimension : MaxEdge;
	int32 Layers = MaxSlices;
	int32 MipLimit = MaxLevels;
	bool bStream = Profile.bTextureStreaming && Desc.bStreamable;
	if (Layout.IsLayered())
	{
		const FRenderTargetLimits* Caps = Profile.RenderTargets.Get();
		if (!Caps)
		{
			Error = TEXT("No device limits for layered texture resources.");
			return false;
		}
		MipLimit = Caps->MipCount;
		if (Desc.Shape == EShape::Volume)
		{
			// The volume only needs sampling support, not a 3D render target.
			Limit = Caps->SampledVolumeEdge;
			bStream &= Profile.bVolumeTextureStreaming;
		}
		else
		{
			Layers = Caps->ArrayLayers;
			if (Desc.Slices > Layers)
			{
				Error = FString::Printf(TEXT("A texture array needs %d layers. The device supports %d."), Desc.Slices,
				                        Layers);
				return false;
			}
			bStream &= Profile.bTextureArrayStreaming;
		}
	}
	if (Desc.TileSize)
	{
		if (Desc.TileSize + Desc.Border * 2 > Limit)
		{
			Error = TEXT("This target cannot sample the required virtual texture tiles.");
			return false;
		}
	}
	else if (Desc.Usage != EUsage::CPU)
	{
		Out.First = Layout.FirstFitting(Out.First, Desc.Levels, Limit, Layers, MipLimit, bSingleLevel);
		if (Out.First >= Desc.Levels)
		{
			Error = TEXT("No mip fits the running device's texture limits.");
			return false;
		}
		if (bSingleLevel)
		{
			Desc.Levels = Out.First + 1;
		}
	}

	Out.Format = SelectFormat(Desc, Out.First, Profile);
	if (!Supports(Profile, Desc, Out.First, Out.Format))
	{
		Error = FString::Printf(TEXT("Required texture format %s is unavailable for this texture shape."),
		                        GetPixelFormatString(Out.Format));
		return false;
	}
	const FPixelFormatInfo& Info = GPixelFormats[Out.Format];
	Out.FirstInline = bStream ? Layout.FirstResident(Out.First, Desc.Levels, Profile.MinResidentTextureMips,
	                                                 Info.BlockSizeX, Info.BlockSizeY)
	                          : Out.First;
	return true;
}

bool WriteMip(FArchive& Writer, const FMipView& Mip, EPixelFormat Format, const FDescription& Desc, bool bDxt5Normals,
              FResourceArtifact* External)
{
	int32 Size = static_cast<int32>(EncodedSize(Format, Mip));
	if (External)
	{
		auto WriteData = [&](FArchive& Bulk)
		{
			WritePixels(Bulk, Mip, Format, Desc, bDxt5Normals);
			return !Bulk.IsError();
		};
		if (!WriteExternalBulk(Writer, *External, Size, WriteData))
		{
			return false;
		}
	}
	else
	{
		uint32 Flags = BULKDATA_ForceInlinePayload | BULKDATA_SingleUse;
		int64 InlineOffset = 0;
		Writer << Flags << Size << Size << InlineOffset;
		WritePixels(Writer, Mip, Format, Desc, bDxt5Normals);
	}
	int32 Width = Mip.Width;
	int32 Height = Mip.Height;
	int32 Depth = Desc.Shape == EShape::Cube ? 1 : Mip.Planes;
	Writer << Width << Height << Depth;
	return !Writer.IsError();
}

void WriteCpuCopy(FArchive& Writer, const FDescription& Desc, const FMipView& Source)
{
	int32 Width = Source.Width;
	int32 Height = Source.Height;
	int32 Slices = 1;
	uint8 Format = Desc.Format;
	uint8 Gamma = Desc.Gamma;
	int64 Count = Source.Bytes.Num();
	Writer << Width << Height << Slices << Format << Gamma << Count;
	Writer.Serialize(const_cast<uint8*>(Source.Bytes.GetData()), Count);
}

bool WriteTexture(FResourceArtifact& Output, EPixelFormat Format, const FDescription& Desc, const FMips& Mips,
                  int32 First, int32 FirstInline, const FVirtualTexturePlan& Plan, bool bDxt5Normals)
{
	FMemoryWriter Writer(Output.Bytes, true);
	FString Name(GetPixelFormatString(Format));
	Output.Names.Add(Name);
	Output.Relocations.Add({0, ERelocation::Name, 0, 0});
	uint64 NamePlaceholder = 0;
	Writer << NamePlaceholder;
	const int64 SkipPosition = Writer.Tell();
	int64 Skip = 0;
	Writer << Skip;

	// The UE 5.6 cooked bulk path starts with 16 reserved zero bytes, including the DDC selector.
	uint64 Reserved = 0;
	Writer << Reserved << Reserved;
	const bool bCpu = Desc.Usage == EUsage::CPU;
	const bool bCube = Desc.Shape == EShape::Cube || Desc.Shape == EShape::CubeArray;
	// Native headers describe the full pyramid. SerializeCooked resolves
	// the loaded extent from the first retained mip or virtual tile set.
	int32 Width = bCpu ? 4 : Desc.Width * Desc.Blocks.Columns;
	int32 Height = bCpu ? 4 : Desc.Height * Desc.Blocks.Rows;
	uint32 Packed = Desc.Slices | (bCube ? 1u << 31 : 0u) | (bCpu ? 1u << 29 : 0u);
	Writer << Width << Height << Packed << Name;
	if (bCpu)
	{
		WriteCpuCopy(Writer, Desc, Mips[0]);
	}
	bool bVirtual = Desc.TileSize != 0;
	int32 Count = bVirtual ? 0 : Mips.Num() - First;
	Writer << First << Count;
	if (bCpu)
	{
		// CPU-only textures still have the native 4x4 black GPU placeholder.
		uint8 Placeholder[64]{};
		for (int32 Alpha = 3; Alpha < 64; Alpha += 4)
		{
			Placeholder[Alpha] = 255;
		}
		if (!WriteMip(Writer, {4, 4, 1, Placeholder}, Format, Desc, bDxt5Normals, nullptr))
		{
			return false;
		}
	}
	else
	{
		for (int32 Level = First; Level < First + Count; ++Level)
		{
			if (!WriteMip(Writer, Mips[Level], Format, Desc, bDxt5Normals, Level < FirstInline ? &Output : nullptr))
			{
				return false;
			}
		}
	}
	Writer << bVirtual;
	if (bVirtual && !WriteVirtualTexture(Writer, Output, Desc, Mips, Plan, Format, bDxt5Normals))
	{
		return false;
	}
	Skip = Writer.Tell() - SkipPosition;
	Writer.Seek(SkipPosition);
	Writer << Skip;
	Writer.Seek(SkipPosition + Skip);
	return !Writer.IsError();
}
} // namespace Texture

bool AppendTextureMipKey(const FResourceSlot& Slot, const FModPlatformProfile& Profile, TArray<FString>& Fields,
                         FString& Error)
{
	FMemoryReaderView Reader(MakeMemoryView(Slot.Input));
	Texture::FDescription Desc;
	Desc.Serialize(Reader);
	if (Reader.IsError() || !Texture::IsPixelLayoutValid(Desc))
	{
		Error = TEXT("Invalid texture mip settings.");
		return false;
	}
	Texture::FResolvedMips Resolved;
	if (!Texture::ResolveMips(Profile, Desc, Resolved, Error))
	{
		return false;
	}
	// Include the selected result, so switches for unrelated texture
	// types cannot invalidate an otherwise identical resource.
	Fields.Add(LexToString(Resolved.First));
	Fields.Add(LexToString(Desc.Levels));
	Fields.Add(LexToString(Resolved.FirstInline));
	Fields.Add(GetPixelFormatString(Resolved.Format));
	return true;
}

bool BuildTexture(const FResourceSlot& Slot, const FModPlatformProfile& Profile, FResourceArtifact& Out, FString& Error)
{
	using namespace Texture;
	FDescription Desc;
	FMips Mips;
	if (!Slot.Kind.Equals(TEXT("Texture"), ESearchCase::CaseSensitive) || !ReadPlanes(Slot, Desc, Mips))
	{
		Error = TEXT("Invalid texture descriptor or mip chain.");
		return false;
	}

	FResolvedMips Resolved;
	if (!ResolveMips(Profile, Desc, Resolved, Error))
	{
		return false;
	}
	if (Desc.Blocks.Cells.IsEmpty())
	{
		Mips.SetNum(Desc.Levels, EAllowShrinking::No);
	}
	const int32 First = Resolved.First;
	const int32 FirstInline = Resolved.FirstInline;
	const EPixelFormat Format = Resolved.Format;

	// Reserve a conservative bound for fixed metadata, per-level headers and the CPU placeholder
	// before converting any expanded block tail to a 32-bit memory archive.
	int64 InlineBytes = 4096;
	int64 BulkBytes = 0;
	int32 BulkCount = FirstInline - First;
	FVirtualTexturePlan Plan;
	if (Desc.TileSize)
	{
		if (!PlanVirtualTexture(Desc, Mips, First, Format, Plan))
		{
			Error = TEXT("Invalid or oversized virtual page layout.");
			return false;
		}
		InlineBytes += Plan.Metadata;
		BulkBytes = Plan.Bulk;
		BulkCount = Plan.ChunkSizes.Num();
	}
	else
	{
		for (int32 Level = First; Level < Mips.Num(); ++Level)
		{
			const int64 Size = Desc.Usage == EUsage::CPU ? Mips[Level].Bytes.Num() : EncodedSize(Format, Mips[Level]);
			if (Level < FirstInline)
			{
				BulkBytes += Size;
			}
			else
			{
				InlineBytes += Size;
			}
		}
	}
	if (InlineBytes + BulkBytes > MaxSectionSize)
	{
		Error = TEXT("Texture platform output exceeds the package limit.");
		return false;
	}
	FResourceArtifact Output;
	Output.Bytes.Reserve(static_cast<int32>(InlineBytes));
	Output.Bulk.Reserve(static_cast<int32>(BulkBytes));
	Output.BulkOffsets.Reserve(BulkCount);
	if (!WriteTexture(Output, Format, Desc, Mips, First, FirstInline, Plan, Profile.bDxt5Normals) ||
	    Output.Bytes.Num() > InlineBytes || Output.Bulk.Num() != BulkBytes || Output.BulkOffsets.Num() != BulkCount)
	{
		Error = TEXT("Texture data could not be encoded for the active platform.");
		return false;
	}
	Out = MoveTemp(Output);
	return true;
}
} // namespace ModContent
