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
	if (!Desc.HasValidDimensions() || Desc.Format >= ERawImageFormat::MAX ||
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
	if (!IsSupportedVersion(Slot.Version) || !Slot.Dependencies.IsEmpty() || Slot.Input.IsEmpty() ||
	    Slot.Input.Num() > MaxSectionSize)
	{
		return false;
	}
	FMemoryReaderView Reader(MakeMemoryView(Slot.Input));
	Desc.Serialize(Reader, Slot.Version);
	if (Reader.IsError() || !IsPixelLayoutValid(Desc) || (Desc.bHighQuality && !IsHighQualityColor(Desc)) ||
	    (Desc.bStreamable && !IsStreamable(Desc)))
	{
		return false;
	}
	int32 Cursor = static_cast<int32>(Reader.Tell());
	const int64 Stride = ERawImageFormat::GetBytesPerPixel(static_cast<ERawImageFormat::Type>(Desc.Format));
	for (int32 Level = 0; Level < Desc.Levels; ++Level)
	{
		const int32 Width = FMath::Max(1, Desc.Width >> Level);
		const int32 Height = FMath::Max(1, Desc.Height >> Level);
		const int32 Planes = Desc.PlaneCount(Level);
		const int64 Size = Stride * Width * Height * Planes;
		if (Size <= 0 || Size > Slot.Input.Num() - Cursor)
		{
			return false;
		}
		Mips.Add(
		    {Width, Height, Planes, TConstArrayView<uint8>(Slot.Input.GetData() + Cursor, static_cast<int32>(Size))});
		Cursor += static_cast<int32>(Size);
	}
	return Cursor == Slot.Input.Num();
}

bool Supports(const FModPlatformProfile& Profile, EPixelFormat Format)
{
	return Profile.PixelFormats.Contains(GPixelFormats[Format].Name);
}

EPixelFormat SelectFormat(const FDescription& Desc, const FMipView& Top, const FModPlatformProfile& Profile,
                          bool bHighQuality)
{
	if (Desc.Usage != EUsage::CPU)
	{
		switch (Desc.Format)
		{
		case ERawImageFormat::G8:
			if (Desc.Usage == EUsage::Scalar && Desc.Shape != EShape::Volume &&
			    (Desc.TileSize || ((Top.Width | Top.Height) & 3) == 0) && Supports(Profile, PF_BC4))
			{
				return PF_BC4;
			}
			if (Supports(Profile, PF_G8))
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
	if ((Desc.TileSize || ((Top.Width | Top.Height) & 3) == 0) && Desc.Shape != EShape::Volume)
	{
		if (Desc.Usage == EUsage::Normal)
		{
			if (Profile.bDxt5Normals && Supports(Profile, PF_DXT5))
			{
				return PF_DXT5;
			}
			const bool bMobile = Profile.Platform == TEXT("IOS") || Profile.Platform == TEXT("Android");
			if (!bMobile && !Profile.bDxt5Normals && Supports(Profile, PF_BC5))
			{
				return PF_BC5;
			}
			if (Supports(Profile, PF_ASTC_4x4))
			{
				return PF_ASTC_4x4;
			}
		}
		if (Desc.Usage == EUsage::RGB || Desc.Usage == EUsage::RGBA)
		{
			// Prefer high precision blocks where the running RHI supports
			// them. All other devices consume the same original pixels.
			if (bHighQuality && Supports(Profile, PF_BC7))
			{
				return PF_BC7;
			}
			const EPixelFormat Dxt = Desc.Usage == EUsage::RGBA ? PF_DXT5 : PF_DXT1;
			const EPixelFormat Etc = Desc.Usage == EUsage::RGBA ? PF_ETC2_RGBA : PF_ETC2_RGB;
			for (EPixelFormat Candidate : {bHighQuality ? PF_ASTC_4x4 : Dxt, bHighQuality ? Dxt : PF_ASTC_4x4, Etc})
			{
				if (Supports(Profile, Candidate))
				{
					return Candidate;
				}
			}
		}
	}
	return Supports(Profile, PF_B8G8R8A8) ? PF_B8G8R8A8 : PF_R8G8B8A8;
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
bool SelectDeviceMips(const FModPlatformProfile& Profile, FDescription& Desc, int32& First, FString& Error)
{
	if (Desc.Group.IsEmpty())
	{
		First = Desc.LodBias;
		return true;
	}
	const FTextureGroupSettings* Group = Profile.TextureGroups.Find(Desc.Group);
	if (!Group)
	{
		Error = TEXT("Unknown texture group in this device profile: ") + Desc.Group;
		return false;
	}
	const bool bVirtual = Desc.TileSize != 0 && Profile.bVirtualTexturing;
	if (!bVirtual && Desc.bInheritMips && Group->bNoMips)
	{
		Desc.Levels = 1;
		First = 0;
		Desc.bStreamable = false;
		return true;
	}
	if (Desc.bInheritLoad && Group->bOnlyFirst)
	{
		Desc.bStreamable = false;
	}

	// The group restricts the top mip, not the bottom of the chain.
	// Cinematic levels remain in the package for UE to manage at runtime.
	const int32 MaxLod = FImageCoreUtils::GetMipCountFromDimensions(Desc.Width, Desc.Height, 0, false) - 1;
	const int64 Bias = (bVirtual ? Group->VirtualBias : Group->Bias) + Desc.LodBias;
	const int32 Min = bVirtual ? 0 : Group->MinLod;
	const int32 Max = bVirtual ? Group->MaxVirtualLod : Group->MaxLod;
	const int64 Wanted = FMath::Clamp<int64>(MaxLod - Bias, Min, Max);
	First = FMath::Clamp(MaxLod - static_cast<int32>(Wanted), 0, Desc.Levels - 1);
	return true;
}

int32 FirstResidentMip(const FMips& Mips, int32 First, EPixelFormat Format, int32 MinResidentMips)
{
	// Work in source mip indices. A bias or device limit can strip the
	// whole streaming prefix, but cannot reduce the required inline tail.
	const int32 LastStart = Mips.Num() - FMath::Max(1, MinResidentMips);
	const FPixelFormatInfo& Info = GPixelFormats[Format];
	int32 Level = First;
	while (Level < LastStart)
	{
		// Each possible top mip must be a whole number of device blocks.
		// The selected format already meets this condition at First.
		const FMipView& Next = Mips[Level + 1];
		if (Next.Width % Info.BlockSizeX || Next.Height % Info.BlockSizeY)
		{
			break;
		}
		++Level;
	}
	return Level;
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
                  int32 First, int32 FirstInline, bool bDxt5Normals)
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
	int32 Width = bCpu ? 4 : Desc.Width;
	int32 Height = bCpu ? 4 : Desc.Height;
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
	if (bVirtual &&
	    !WriteVirtualTexture(Writer, Output, Desc, MakeArrayView(Mips).RightChop(First), Format, bDxt5Normals))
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
	if (Slot.Version != Texture::ProfileVersion)
	{
		return true;
	}
	FMemoryReaderView Reader(MakeMemoryView(Slot.Input));
	Texture::FDescription Desc;
	Desc.Serialize(Reader, Slot.Version);
	if (Reader.IsError() || !Desc.HasValidDimensions())
	{
		Error = TEXT("Invalid texture mip settings.");
		return false;
	}
	int32 First;
	if (!Texture::SelectDeviceMips(Profile, Desc, First, Error))
	{
		return false;
	}
	// All source fields are already hashed. A profile switch should only
	// invalidate pyramids whose selected mip range or residency changed.
	Fields.Add(LexToString(First));
	Fields.Add(LexToString(Desc.Levels));
	Fields.Add(LexToString(Desc.bStreamable && Profile.bTextureStreaming));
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

	const int32 Limit = Profile.MaxTextureDimension > 0 ? Profile.MaxTextureDimension : MaxEdge;
	// UTexture2D uses VT only when both the authored request and platform VTData are present.
	// A target without virtual texturing builds the same source pyramid as conventional resident mips.
	if (!Profile.bVirtualTexturing)
	{
		Desc.TileSize = 0;
		Desc.Border = 0;
		Desc.AddressX = 0;
		Desc.AddressY = 0;
	}
	int32 First = 0;
	if (!SelectDeviceMips(Profile, Desc, First, Error))
	{
		return false;
	}
	Mips.SetNum(Desc.Levels, EAllowShrinking::No);
	if (Desc.TileSize != 0)
	{
		if (Desc.TileSize + Desc.Border * 2 > Limit)
		{
			Error = TEXT("This target cannot sample the required virtual texture tiles.");
			return false;
		}
	}
	else if (Desc.Usage != EUsage::CPU)
	{
		while (First < Mips.Num() && FMath::Max(Mips[First].Width, Mips[First].Height) > Limit)
		{
			++First;
		}
	}
	if (!Mips.IsValidIndex(First))
	{
		Error = TEXT("No mip fits the running device's texture limit.");
		return false;
	}
	const EPixelFormat Format = SelectFormat(Desc, Mips[First], Profile, Desc.bHighQuality);
	if (!Supports(Profile, Format))
	{
		Error = FString::Printf(TEXT("Required texture format %s is unavailable."), GetPixelFormatString(Format));
		return false;
	}

	const int32 FirstInline = Desc.bStreamable && Profile.bTextureStreaming
	                              ? FirstResidentMip(Mips, First, Format, Profile.MinResidentTextureMips)
	                              : First;

	// Reserve a conservative bound for fixed metadata, per-level headers and the CPU placeholder
	// before converting any expanded block tail to a 32-bit memory archive.
	int64 InlineBytes = 4096;
	int64 BulkBytes = 0;
	int32 BulkCount = FirstInline - First;
	if (Desc.TileSize)
	{
		const FVirtualTextureSize Size = VirtualTextureBound(Desc, MakeArrayView(Mips).RightChop(First), Format);
		InlineBytes += Size.Metadata;
		BulkBytes = Size.Bulk;
		BulkCount = Size.Chunks;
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
	if (!WriteTexture(Output, Format, Desc, Mips, First, FirstInline, Profile.bDxt5Normals) ||
	    Output.Bytes.Num() > InlineBytes || Output.Bulk.Num() != BulkBytes || Output.BulkOffsets.Num() != BulkCount)
	{
		Error = TEXT("Texture data could not be encoded for the active platform.");
		return false;
	}
	Out = MoveTemp(Output);
	return true;
}
} // namespace ModContent
