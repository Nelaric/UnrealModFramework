// Copyright (c) 2026 Nelaric Contributors
/** @file ModSurfacePermutation.h
 * @brief Selects the rendering pins in the player.
 */
#pragma once

#include <cstdint>

/// Device selections for portable material programs.
namespace ModContent::SurfaceIR
{
/// Pin zero is the default of each kind of switch.
struct FPermutation
{
	/// One for ES3.1, two for SM5 and three for SM6.
	std::int32_t Feature = 0;
	/// UE quality indices shifted by one, or zero for universal maps.
	std::int32_t Quality = 0;
	/// One for mobile, two for deferred and three for forward shading.
	std::int32_t Path = 0;
	/// True when the host compiles virtual texture samples.
	bool bVirtualTexturing = false;

	/** @brief Converts the device feature and renderer state to graph pins.
	 * @param FeaturePin Resolved feature branch.
	 * @param QualityLevel Active UE quality level or four for universal.
	 * @param Forward Whether the shader platform uses forward shading.
	 * @param VirtualTexturing Whether UE enables virtual textures.
	 * @return Target pins, or all zeros for an invalid device selection.
	 */
	static constexpr FPermutation ForDevice(std::int32_t FeaturePin, std::int32_t QualityLevel, bool Forward,
	                                        bool VirtualTexturing)
	{
		if (FeaturePin < 1 || FeaturePin > 3 || QualityLevel < 0 || QualityLevel > 4)
		{
			return {};
		}
		// UE checks forward shading before the mobile feature level.
		return {FeaturePin, QualityLevel == 4 ? 0 : QualityLevel + 1, Forward ? 3 : (FeaturePin == 1 ? 1 : 2),
		        VirtualTexturing};
	}

	/** @brief Follows a connected override or the switch's default.
	 * @param Inputs Prevalidated switch input indices in wire order.
	 * @param Pin Switch pin from this permutation.
	 * @return The selected expression index.
	 */
	static constexpr std::int32_t Select(const std::int32_t (&Inputs)[5], std::int32_t Pin)
	{
		return Inputs[Pin] == -1 ? Inputs[0] : Inputs[Pin];
	}
};
} // namespace ModContent::SurfaceIR
