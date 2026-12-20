// Copyright (c) 2026 Nelaric Contributors
/** @file ModAnimationKeySchedule.h
 * @brief Selects equally spaced skeletal keys after device sampling.
 */
#pragma once

#include <cstdint>

/// Timing for the native constant-key animation codec.
namespace ModContent::AnimWire
{
/// A position in the target track, before any keys are removed.
struct FKeyPosition
{
	/// Last sample needed to evaluate this position.
	std::int32_t Right = 0;
	/// Zero selects Right. Otherwise interpolate from Right - 1.
	float Fraction = 0.f;
};

/// One mapping shared by position, rotation and scale on every bone.
struct FKeySchedule
{
	/// Number of samples on the target platform's original time grid.
	std::int32_t Input = 0;
	/// Number of samples stored in each varying native channel.
	std::int32_t Output = 0;

	/** @brief Resolves an asset's frame stripping policy for a device.
	 * @param Keys Keys at the target rate, including both endpoints.
	 * @param DefaultKeys Keys at the default rate, zero for an opt-out.
	 * @param Divisor Zero for standard half rate, one for no stripping,
	 * or a platform-specific variable factor.
	 * @param Enabled Whether this device requests frame stripping.
	 * @param AllowOdd Whether odd interval counts are eligible.
	 * @return The input and retained counts. Both endpoints always fit.
	 * @pre Keys is between two and the portable sample limit.
	 */
	static constexpr FKeySchedule Select(std::int32_t Keys, std::int32_t DefaultKeys, std::int32_t Divisor,
	                                     bool Enabled, bool AllowOdd)
	{
		// UE decides eligibility on the sequence's default sampling
		// clock and then reduces the target platform's sampled tracks.
		const bool Odd = (DefaultKeys & 1) == 0;
		if (!Enabled || DefaultKeys <= 10 || (Odd && !AllowOdd) || Keys <= 2 || Divisor < 0 || Divisor == 1 ||
		    Divisor >= Keys)
		{
			return {Keys, Keys};
		}
		// Standard stripping keeps every second interval on even clips.
		// A variable factor divides the key count including the end key.
		const auto Count = Divisor ? Keys / Divisor : (Keys + 1) / 2;
		return {Keys, Count < 2 ? 2 : Count};
	}

	/** @brief Locates a retained key in the original target samples.
	 * @param Index Output key ordinal from zero through Output - 1.
	 * @return Exact key or the two adjacent samples and their fraction.
	 * @pre A validated schedule with at least two output keys.
	 * @details Integer division keeps both endpoints exact even on a
	 * long clip with a nonintegral interval ratio.
	 */
	constexpr FKeyPosition At(std::int32_t Index) const
	{
		if (Input == Output)
		{
			return {Index, 0.f};
		}
		const auto Position = std::int64_t(Index) * (Input - 1);
		const auto Denominator = Output - 1;
		const auto Left = static_cast<std::int32_t>(Position / Denominator);
		const auto Remainder = Position % Denominator;
		if (!Remainder)
		{
			return {Left, 0.f};
		}
		return {Left + 1, static_cast<float>(Remainder) / static_cast<float>(Denominator)};
	}
};
} // namespace ModContent::AnimWire
