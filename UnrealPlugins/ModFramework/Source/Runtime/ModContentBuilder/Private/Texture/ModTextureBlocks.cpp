// Copyright (c) 2026 Nelaric Contributors
/** @file ModTextureBlocks.cpp
 * @brief Encodes each 4x4 footprint with the target's block format.
 * @details Each row is independent. Edge texels are replicated for
 * partial blocks at the end of a mip pyramid.
 */
#include "ModTextureBlocks.h"

#include "ModASTCEncoder.h"
#include "ModBC7Encoder.h"
#include "ModBCEncoder.h"
#include "ModETCEncoder.h"
#include "ModNormalBlocks.h"

#include "Async/ParallelFor.h"

namespace ModContent::Texture
{
namespace Blocks
{
void EncodeBlock(EPixelFormat Format, const FColor* Colors, EUsage Usage, bool bDxt5Normals, uint8* Block)
{
	switch (Format)
	{
	case PF_BC4:
		EncodeChannel(Colors, &FColor::R, Block);
		break;
	case PF_BC5:
		EncodeChannel(Colors, &FColor::R, Block);
		EncodeChannel(Colors, &FColor::G, Block + 8);
		break;
	case PF_BC7:
		EncodeBC7(Colors, Usage == EUsage::RGBA, Block);
		break;
	case PF_DXT1:
		EncodeColor(Colors, /*bAllowMidpoint=*/true, Block);
		break;
	case PF_DXT5:
		EncodeChannel(Colors, &FColor::A, Block);
		if (Usage == EUsage::Normal && bDxt5Normals)
		{
			// The AG shader reconstructs Z. Fitting the other color
			// channels would bias the endpoints used for normal Y.
			FColor Green[16];
			for (int32 I = 0; I < 16; ++I)
			{
				Green[I] = FColor(255, Colors[I].G, 255);
			}
			EncodeColor(Green, /*bAllowMidpoint=*/false, Block + 8);
		}
		else
		{
			EncodeColor(Colors, /*bAllowMidpoint=*/false, Block + 8);
		}
		break;
	case PF_ETC2_RGB:
		EncodeEtcColor(Colors, Block);
		break;
	case PF_ETC2_RGBA:
		EncodeEtcAlpha(Colors, Block);
		EncodeEtcColor(Colors, Block + 8);
		break;
	case PF_ASTC_4x4:
		if (Usage == EUsage::Normal)
		{
			EncodeNormalAstc(Colors, bDxt5Normals, Block);
		}
		else
		{
			EncodeAstc(Colors, Usage == EUsage::RGBA, Block);
		}
		break;
	default:
		checkNoEntry();
	}
}
} // namespace Blocks

void EncodeBlocks(EPixelFormat Format, int32 Width, int32 Height, int32 Planes, TConstArrayView<uint8> Source,
                  EUsage Usage, bool bDxt5Normals, TArrayView<uint8> Output)
{
	const int32 Columns = FMath::DivideAndRoundUp(Width, 4);
	const int32 Rows = FMath::DivideAndRoundUp(Height, 4);
	const int32 BlockSize = GPixelFormats[Format].BlockBytes;
	const int32 PixelSize = Format == PF_BC4 ? 1 : 4;
	ParallelFor(TEXT("ModTexture.EncodeBlocks"), Rows * Planes, FMath::Max(1, 1024 / Columns),
	            [=](int32 Row)
	            {
		            const int32 PlaneBase = (Row / Rows) * Height;
		            const int32 Y = (Row % Rows) * 4;
		            for (int32 Column = 0; Column < Columns; ++Column)
		            {
			            FColor Colors[16];
			            for (int32 I = 0; I < 16; ++I)
			            {
				            const int32 V = PlaneBase + FMath::Min(Y + I / 4, Height - 1);
				            const int32 U = FMath::Min(Column * 4 + I % 4, Width - 1);
				            const uint8* Pixel = Source.GetData() + (V * Width + U) * PixelSize;
				            Colors[I] = PixelSize == 1 ? FColor(Pixel[0], 0, 0)
				                                       : FColor(Pixel[2], Pixel[1], Pixel[0], Pixel[3]);
				            if (Usage == EUsage::Normal)
				            {
					            Colors[I].A = bDxt5Normals ? Colors[I].R : Colors[I].G;
				            }
			            }
			            Blocks::EncodeBlock(Format, Colors, Usage, bDxt5Normals,
			                                Output.GetData() + (Row * Columns + Column) * BlockSize);
		            }
	            });
}
} // namespace ModContent::Texture
