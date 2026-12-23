// Copyright (c) 2026 Nelaric Contributors
/** @file ModSurfaceLayout.h
 * @brief Maps the editor's texture references to a cooked surface.
 */
#pragma once

#include <cstdint>

/// Resource bindings selected while compiling portable surfaces.
namespace Mod::Editor
{
/// Indices of actual sampler inputs in the authored texture cache.
struct FSurfaceLayout
{
	/// Five sample roles, each covering all 160 device and quality choices.
	static constexpr std::int32_t Limit = 5 * 160;
	/// Positions in the authored cache, in runtime texture order.
	std::int32_t Source[Limit]{};
	/// Number of entries used in Source.
	std::int32_t Count = 0;

	/** @brief Assigns dense runtime ordinals in original cache order.
	 * @param Total Number of references in the authored cache.
	 * @param Bindings Active source indices, replaced by runtime ordinals.
	 * @param Size Number of entries in Bindings.
	 * @pre Bindings contains Size writable elements.
	 * @details Different parameters may use the same default texture.
	 * @return False for missing or out-of-range references.
	 */
	bool Resolve(std::int32_t Total, std::int32_t* Bindings, std::int32_t Size)
	{
		if (Total <= 0 || Total > Limit || Size <= 0 || Size > Limit || !Bindings)
		{
			return false;
		}
		std::int32_t Ordinals[Limit]{};
		for (std::int32_t I = 0; I < Size; ++I)
		{
			if (Bindings[I] < 0 || Bindings[I] >= Total)
			{
				return false;
			}
			Ordinals[Bindings[I]] = 1;
		}
		Count = 0;
		for (std::int32_t I = 0; I < Total; ++I)
		{
			if (Ordinals[I])
			{
				Source[Count] = I;
				Ordinals[I] = Count++;
			}
		}
		for (std::int32_t I = 0; I < Size; ++I)
		{
			Bindings[I] = Ordinals[Bindings[I]];
		}
		return true;
	}
};
} // namespace Mod::Editor
