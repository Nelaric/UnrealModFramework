// Copyright (c) 2026 Nelaric Contributors
/** @file ModSurfaceLayout.h
 * @brief Maps the editor's texture references to a cooked surface.
 */
#pragma once

#include <cstdint>

/// Resource bindings selected while compiling portable surfaces.
namespace Mod::Editor
{
/// Bidirectional indices between an authored cache and a shader recipe.
struct FSurfaceLayout
{
	/// Positions in the authored cache, in runtime texture order.
	std::int32_t Source[3] = {-1, -1, -1};
	/// Number of entries used in Source.
	std::int32_t Count = 0;
	/// Position of the color map in the runtime table.
	std::int32_t Color = -1;
	/// Position of the optional normal map in the runtime table.
	std::int32_t Normal = -1;
	/// Position of the optional ORM map in the runtime table.
	std::int32_t Masks = -1;

	/** @brief Maps each live texture to one unique slot in cache order.
	 * @param Total Number of references in the authored cache.
	 * @param RGB Color texture index.
	 * @param N Normal texture index or -1.
	 * @param ORM Packed mask index or -1.
	 * @return False for missing, out-of-range or aliased bindings.
	 */
	bool Resolve(std::int32_t Total, std::int32_t RGB, std::int32_t N, std::int32_t ORM)
	{
		if (RGB < 0 || N < -1 || ORM < -1 || RGB >= Total || N >= Total || ORM >= Total || RGB == N || RGB == ORM ||
		    (N >= 0 && N == ORM))
		{
			return false;
		}
		// The rank of an input is the number of live references before it.
		// A default might be hidden at one call but still be live at another.
		const auto Rank = [&](std::int32_t Index)
		{
			if (Index < 0)
			{
				return -1;
			}
			return int(RGB < Index) + int(N >= 0 && N < Index) + int(ORM >= 0 && ORM < Index);
		};
		Count = 1 + int(N >= 0) + int(ORM >= 0);
		Color = Rank(RGB);
		Normal = Rank(N);
		Masks = Rank(ORM);
		Source[Color] = RGB;
		if (Normal >= 0)
		{
			Source[Normal] = N;
		}
		if (Masks >= 0)
		{
			Source[Masks] = ORM;
		}
		return true;
	}
};
} // namespace Mod::Editor
