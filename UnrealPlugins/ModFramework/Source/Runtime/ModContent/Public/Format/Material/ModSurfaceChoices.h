// Copyright (c) 2026 Nelaric Contributors
/** @file ModSurfaceChoices.h
 * @brief Keeps texture selection independent of the authoring renderer.
 */
#pragma once

#include "ModSurfacePermutation.h"

namespace ModContent::SurfaceIR
{
/// Independent target decisions used by UE material switches.
enum class ESwitchAxis : std::uint8_t
{
	/// Feature level including the default input.
	Feature,
	/// Quality level including the universal map.
	Quality,
	/// Mobile, deferred or forward shading, or the default.
	Path,
	/// UE's No and Yes pins for virtual texture support.
	VirtualTexture
};

/// One selection per combination of device and quality pins.
struct FTextureChoice
{
	/// Include defaults so missing pins never depend on the authoring RHI.
	static constexpr std::int32_t Count = 2 * 4 * 5 * 4;
	/// Author IDs span all roles. Local indices fit in one byte on disk.
	std::uint16_t Slots[Count]{};

	/** @brief Fills a leaf with a single binding.
	 * @param Value Index identifying the texture.
	 */
	constexpr void Fill(std::uint16_t Value)
	{
		for (auto& Slot : Slots)
		{
			Slot = Value;
		}
	}

	/** @brief Looks up a device selection without evaluating shader code.
	 * @param Pins Validated pins of the host shader permutation.
	 * @return The binding for this texture role.
	 */
	constexpr std::uint16_t At(const FPermutation& Pins) const
	{
		return Slots[((Pins.bVirtualTexturing * 4 + Pins.Feature) * 5 + Pins.Quality) * 4 + Pins.Path];
	}

	/** @brief Combines nested switches at the same target coordinates.
	 * @param Axis Dimension selected by the current switch.
	 * @param Inputs Default and override tables. Null inherits the default.
	 * @pre The default is connected and every input is already resolved.
	 */
	constexpr void Combine(ESwitchAxis Axis, const FTextureChoice* const (&Inputs)[5])
	{
		for (std::int32_t I = 0; I < Count; ++I)
		{
			const std::int32_t Pin = Axis == ESwitchAxis::Feature   ? (I / 20) % 4
			                         : Axis == ESwitchAxis::Quality ? (I / 4) % 5
			                         : Axis == ESwitchAxis::Path    ? I % 4
			                                                        : I / (Count / 2);
			const FTextureChoice* Input = Inputs[Pin] ? Inputs[Pin] : Inputs[0];
			Slots[I] = Input->Slots[I];
		}
	}

	/** @brief Converts author-side sample IDs into local option indices.
	 * @param Available Number of one-based sample IDs available.
	 * @param Sources Receives the unique sample IDs in first-use order.
	 * @return Binding count, or zero on invalid input.
	 * @details Slots are replaced with their zero-based local indices.
	 */
	constexpr std::int32_t Localize(std::int32_t Available, std::uint16_t (&Sources)[Count])
	{
		std::int32_t Size = 0;
		for (auto& Slot : Slots)
		{
			if (!Slot || Slot > Available)
			{
				return 0;
			}
			std::uint16_t Ordinal = 0;
			while (Ordinal < Size && Sources[Ordinal] != Slot)
			{
				++Ordinal;
			}
			if (Ordinal == Size)
			{
				Sources[Size++] = Slot;
			}
			Slot = Ordinal;
		}
		return Size;
	}

	/** @brief Checks that each option appears in first-use order.
	 * @param Extras Number of additional bindings after the default.
	 * @return False for gaps, unused options or an invalid default.
	 */
	constexpr bool Canonical(std::int32_t Extras) const
	{
		if (Slots[0] != 0 || Extras < 0 || Extras >= Count)
		{
			return false;
		}
		std::int32_t Known = 0;
		for (const auto Slot : Slots)
		{
			if (Slot > Known + 1)
			{
				return false;
			}
			if (Slot > Known)
			{
				++Known;
			}
		}
		return Known == Extras;
	}

	/** @brief Compares all channel choices, including default pins.
	 * @param Other Selection made for another channel.
	 * @return Whether the two channels always read the same binding.
	 */
	constexpr bool operator==(const FTextureChoice& Other) const = default;
};
} // namespace ModContent::SurfaceIR
