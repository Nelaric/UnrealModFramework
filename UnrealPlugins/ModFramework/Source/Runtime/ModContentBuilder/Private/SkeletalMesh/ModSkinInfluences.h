// Copyright (c) 2026 Nelaric Contributors
/** @file ModSkinInfluences.h
 * @brief Fits portable vertex weights to a native skinning layout.
 */
#pragma once

#include <cstdint>

/// Skeletal mesh deformation for the active rendering device.
namespace ModContent::SkinLayout
{
/// UE 5.6 chooses a four, eight or twelve influence vertex format.
struct FInfluencePolicy
{
	/// Upper bound in the portable vertex record.
	static constexpr std::int32_t Maximum = 12;
	/// Largest fixed stride supported by the skin vertex factory.
	static constexpr std::int32_t Fixed = 8;
	/// Smallest fixed stride, even for a rigid vertex.
	static constexpr std::int32_t Minimum = 4;
	/// Maximum usable row length, or zero for an unsupported profile.
	std::int32_t Limit = Maximum;
	/// The variable layout is used strictly above this count.
	std::int32_t Threshold = Fixed;

	/** @brief Resolves a mesh's existing build settings on the player.
	 * @param Asset Explicit LOD limit, or zero to inherit from the game.
	 * @param DefaultLimit Host project limit, zero for no further limit.
	 * @param Unlimited Whether the renderer supports variable rows.
	 * @param VariableThreshold Host GPU skinning threshold.
	 * @param HasProfiles Whether alternate weight tables must be applied.
	 * @return Limits shared by the base and all profiles of this LOD.
	 */
	static constexpr FInfluencePolicy ForLod(std::int32_t Asset, std::int32_t DefaultLimit, bool Unlimited,
	                                         std::int32_t VariableThreshold, bool HasProfiles)
	{
		const auto Requested = Asset > 0 ? Asset : DefaultLimit;
		const auto Bound = Requested > 0 && Requested < Maximum ? Requested : Maximum;
		// UE compares to an unsigned threshold. Negative values disable
		// variable rows just like a threshold of twelve or higher.
		const auto At =
		    Unlimited && VariableThreshold >= 0 && VariableThreshold < Maximum ? VariableThreshold : Maximum;
		if (!HasProfiles)
		{
			return {Bound, At};
		}

		// UE applies profile overrides at a fixed byte stride. A limit
		// of five to seven still selects the padded eight-wide layout.
		const auto Width = At >= Fixed ? Fixed : (At >= Minimum ? Minimum : 0);
		return {Bound < Width ? Bound : Width, At};
	}

	/** @brief Applies the renderer's threshold to one vertex.
	 * @param Count Number of nonzero source weights.
	 * @return Number of influences to keep before quantization.
	 */
	constexpr std::int32_t Retained(std::int32_t Count) const
	{
		const auto Used = Count < Limit ? Count : Limit;
		return Used > Fixed && Used <= Threshold ? Fixed : Used;
	}

	/** @brief Determines whether any row in a section can need fitting.
	 * @param Width Section maximum, including all profile rows.
	 * @return True if even an intermediate count may need reduction.
	 */
	constexpr bool NeedsFit(std::int32_t Width) const
	{
		return Width > Limit || (Width > Fixed && Threshold > Fixed);
	}
};

/// Stack storage for a reduced row, independent of the source archive.
struct FReducedWeights
{
	/// Count byte followed by little-endian bone and weight pairs.
	std::uint8_t Bytes[1 + 4 * FInfluencePolicy::Maximum];

	/** @brief Keeps the strongest weights and restores their unit sum.
	 * @param Source Validated row including the influence count.
	 * @param Keep Desired nonzero count below the original count.
	 * @pre All weights are nonzero and sum to 65535.
	 * @details Ties retain source order. As in UE's bone weight
	 * normalization, carry each division remainder to the next entry
	 * before restoring descending order.
	 */
	void Reduce(const std::uint8_t* Source, std::int32_t Keep)
	{
		struct FPair
		{
			std::uint16_t Bone;
			std::uint16_t Weight;
		};
		FPair Pairs[FInfluencePolicy::Maximum];
		const auto Insert = [&](std::int32_t At, FPair Pair)
		{
			while (At > 0 && Pairs[At - 1].Weight < Pair.Weight)
			{
				Pairs[At] = Pairs[At - 1];
				--At;
			}
			Pairs[At] = Pair;
		};
		for (std::int32_t I = 0; I < Source[0]; ++I)
		{
			const auto* Data = Source + 1 + 4 * I;
			Insert(I, {Read(Data), Read(Data + 2)});
		}
		std::uint32_t Sum = 0;
		for (std::int32_t I = 0; I < Keep; ++I)
		{
			Sum += Pairs[I].Weight;
		}
		std::uint64_t Remainder = 0;
		for (std::int32_t I = 0; I < Keep; ++I)
		{
			auto Pair = Pairs[I];
			const auto Scaled = Pair.Weight * 65535ull + Remainder;
			Pair.Weight = static_cast<std::uint16_t>(Scaled / Sum);
			Remainder = Scaled % Sum;
			Insert(I, Pair);
		}
		Bytes[0] = static_cast<std::uint8_t>(Keep);
		for (std::int32_t I = 0; I < Keep; ++I)
		{
			auto* Data = Bytes + 1 + 4 * I;
			Write(Data, Pairs[I].Bone);
			Write(Data + 2, Pairs[I].Weight);
		}
	}

private:
	static std::uint16_t Read(const std::uint8_t* Data)
	{
		return static_cast<std::uint16_t>(Data[0] | (Data[1] << 8));
	}

	static void Write(std::uint8_t* Data, std::uint16_t Value)
	{
		Data[0] = static_cast<std::uint8_t>(Value);
		Data[1] = static_cast<std::uint8_t>(Value >> 8);
	}
};
} // namespace ModContent::SkinLayout
