// Copyright (c) 2026 Nelaric Contributors
/** @file ModTextureMipLayout.h
 * @brief Dimension and residency rules for physical texture mipmaps.
 */
#pragma once

#include <cstdint>

/// Texture shapes in the portable resource protocol.
namespace ModContent::Texture
{
/// Shapes with distinct slice and mip rules.
enum class EShape : std::uint8_t
{
	/// One two-dimensional image.
	Plane,
	/// Consecutive equally sized images.
	Array,
	/// Six cube faces.
	Cube,
	/// A sequence of complete six-face cubes.
	CubeArray,
	/// Depth reduces with width and height at every mip.
	Volume
};

/// Physical extent of a validated pyramid before device selection.
struct FMipLayout
{
	/// Texture type from the owning resource.
	EShape Shape;
	/// Top image width.
	std::int32_t Width;
	/// Top image height.
	std::int32_t Height;
	/// Array layers, faces or initial volume depth.
	std::int32_t Slices;

	/** @brief Identifies the two layered texture streaming classes.
	 * @return True for a 2D array or a volume.
	 */
	constexpr bool IsLayered() const
	{
		return Shape == EShape::Array || Shape == EShape::Volume;
	}

	/** @brief Determines the plane count at the requested level.
	 * @param Level Valid zero-based index in the authored pyramid.
	 * @return The reduced depth or the unchanged layer or face count.
	 */
	constexpr std::int32_t Planes(std::int32_t Level) const
	{
		return Shape == EShape::Volume ? Extent(Slices, Level) : Slices;
	}

	/** @brief Checks the shape requirements for UE mip streaming.
	 * @return True if the mip dimensions can be halved exactly.
	 * @details Array layers are independent images. Only the depth of
	 * a volume has to be a power of two.
	 */
	constexpr bool CanStream() const
	{
		return (Shape == EShape::Plane || IsLayered()) && PowerOfTwo(Width) && PowerOfTwo(Height) &&
		       (Shape != EShape::Volume || PowerOfTwo(Slices));
	}

	/** @brief Finds a top mip satisfying the active resource limits.
	 * @param First First candidate after resolving device group bias.
	 * @param Levels Number of available levels in the source chain.
	 * @param Edge Maximum dimension for this texture type.
	 * @param Layers Maximum number of 2D array elements.
	 * @param MipLimit Maximum number of mips in the native resource.
	 * @param SingleLevel Keep only the highest fitting resolution.
	 * @return The first usable level or Levels if none can fit.
	 */
	constexpr std::int32_t FirstFitting(std::int32_t First, std::int32_t Levels, std::int32_t Edge, std::int32_t Layers,
	                                    std::int32_t MipLimit, bool SingleLevel) const
	{
		if (First < 0 || Edge < 1 || MipLimit < 1 || (Shape == EShape::Array && Slices > Layers))
		{
			return Levels;
		}
		for (auto Level = First; Level < Levels; ++Level)
		{
			if ((SingleLevel || Levels - Level <= MipLimit) && Extent(Width, Level) <= Edge &&
			    Extent(Height, Level) <= Edge && (Shape != EShape::Volume || Planes(Level) <= Edge))
			{
				return Level;
			}
		}
		return Levels;
	}

	/** @brief Splits streamed levels from the always resident tail.
	 * @param First First retained level, already valid for the format.
	 * @param Levels End of the retained range in source indices.
	 * @param Minimum Host minimum number of resident mipmaps.
	 * @param BlockX Width of one encoded block.
	 * @param BlockY Height of one encoded block.
	 * @return First level whose pixels stay in the package.
	 * @details Every possible top mip must contain complete blocks.
	 * One streaming request transfers every plane in that level.
	 */
	constexpr std::int32_t FirstResident(std::int32_t First, std::int32_t Levels, std::int32_t Minimum,
	                                     std::int32_t BlockX, std::int32_t BlockY) const
	{
		const auto End = Levels - (Minimum > 0 ? Minimum : 1);
		while (First < End && BlockX > 0 && BlockY > 0 && Extent(Width, First + 1) % BlockX == 0 &&
		       Extent(Height, First + 1) % BlockY == 0)
		{
			++First;
		}
		return First;
	}

private:
	static constexpr bool PowerOfTwo(std::int32_t Value)
	{
		return Value > 0 && (Value & (Value - 1)) == 0;
	}

	static constexpr std::int32_t Extent(std::int32_t Size, std::int32_t Level)
	{
		const auto Reduced = Size >> Level;
		return Reduced > 0 ? Reduced : 1;
	}
};
} // namespace ModContent::Texture
