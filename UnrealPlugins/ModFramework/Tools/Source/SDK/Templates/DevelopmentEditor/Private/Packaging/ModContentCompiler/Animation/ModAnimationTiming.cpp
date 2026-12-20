// Copyright (c) 2026 Nelaric Contributors
/** @file ModAnimationTiming.cpp
 * @brief Fits integral sample counts to the exact source duration.
 */
#include "ModAnimationTiming.h"

#include "Animation/ModAnimationFormat.h"

#include <numeric>

namespace Mod::Editor
{
namespace
{
// Divide Frames * Top by Bottom without forming the potentially 82-bit
// product. Each iteration incorporates one more bit of the frame count.
// Both factors in either rate cross product are positive signed int32s,
// so twice the previous remainder plus Top always fits in uint64.
bool CountIntervals(uint32 Frames, uint64 Top, uint64 Bottom, int32& Count, bool& bExact)
{
	uint64 Whole = 0;
	uint64 Remainder = 0;
	for (uint32 Bit = 1u << FMath::FloorLog2(Frames); Bit; Bit >>= 1)
	{
		Remainder = 2 * Remainder + ((Frames & Bit) ? Top : 0);
		Whole = 2 * Whole + Remainder / Bottom;
		Remainder %= Bottom;
		if (Whole >= ModContent::AnimWire::MaxSamples)
		{
			return false;
		}
	}
	// Half intervals round up. Even a very short clip needs both endpoints.
	bExact = Remainder == 0;
	Count = FMath::Max(1, static_cast<int32>(Whole) + (2 * Remainder >= Bottom ? 1 : 0));
	return Count < ModContent::AnimWire::MaxSamples;
}

// Return a diagnostic only on failure. An unused default may be outside
// the sample budget even when all five selected rates fit.
const TCHAR* AlignRate(const FFrameRate& Source, int32 Frames, const FFrameRate& Wanted, FFrameRate& Rate)
{
	if (Wanted.Numerator <= 0 || Wanted.Denominator <= 0)
	{
		return TEXT("Invalid animation rate");
	}
	const uint64 Top = static_cast<uint64>(Source.Denominator) * Wanted.Numerator;
	const uint64 Bottom = static_cast<uint64>(Source.Numerator) * Wanted.Denominator;
	int32 Count;
	bool bExact;
	if (!CountIntervals(Frames, Top, Bottom, Count, bExact))
	{
		return TEXT("Animation exceeds the sample limit");
	}
	if (bExact)
	{
		// Property validation compares both fields, including unreduced rates.
		Rate = Wanted;
		return nullptr;
	}

	// The native decoder derives duration from interval count divided by
	// sample rate. Solve for that rate without rounding either endpoint.
	const int64 Numerator = static_cast<int64>(Count) * Source.Numerator;
	const int64 Denominator = static_cast<int64>(Frames) * Source.Denominator;
	const int64 Divisor = std::gcd(Numerator, Denominator);
	if (Numerator / Divisor > MAX_int32 || Denominator / Divisor > MAX_int32)
	{
		return TEXT("Aligned animation rate exceeds the int32 numerator or denominator limit");
	}
	Rate = FFrameRate(static_cast<int32>(Numerator / Divisor), static_cast<int32>(Denominator / Divisor));
	return nullptr;
}
} // namespace

int32 DefaultAnimationKeys(const FFrameRate& Source, int32 Frames, const FFrameRate& Rate)
{
	if (Frames < 1 || Source.Numerator <= 0 || Source.Denominator <= 0 || Rate.Numerator <= 0 || Rate.Denominator <= 0)
	{
		return 0;
	}
	const uint64 Top = static_cast<uint64>(Source.Denominator) * Rate.Numerator;
	const uint64 Bottom = static_cast<uint64>(Source.Numerator) * Rate.Denominator;
	int32 Count;
	bool bExact;
	return CountIntervals(Frames, Top, Bottom, Count, bExact) ? Count + 1 : 0;
}

bool ResolveAnimationRates(const FFrameRate& Source, int32 Frames, const FPerPlatformFrameRate& Authored,
                           FPerPlatformFrameRate& Resolved, FString& Error)
{
	if (Source.Numerator <= 0 || Source.Denominator <= 0 || Frames < 1 || Frames >= ModContent::AnimWire::MaxSamples ||
	    Authored.Default.Numerator <= 0 || Authored.Default.Denominator <= 0)
	{
		Error = FString::Printf(
		    TEXT("Invalid animation timing for default %d/%d fps (%d source frames at %d/%d fps): "),
		    Authored.Default.Numerator, Authored.Default.Denominator, Frames, Source.Numerator, Source.Denominator);
		return false;
	}

	FFrameRate Rates[ModContent::AnimWire::TargetCount];
	bool bAdjusted = false;
	for (int32 Index = 0; Index < ModContent::AnimWire::TargetCount; ++Index)
	{
		const auto& Target = ModContent::PerPlatform::Targets[Index];
		const FFrameRate Wanted = Authored.GetValueForPlatform(FName(Target.IniName));
		if (const TCHAR* Reason = AlignRate(Source, Frames, Wanted, Rates[Index]))
		{
			Error = FString::Printf(TEXT("%s for %s at %d/%d fps (%d source frames at %d/%d fps): "), Reason,
			                        Target.Platform, Wanted.Numerator, Wanted.Denominator, Frames, Source.Numerator,
			                        Source.Denominator);
			return false;
		}
		bAdjusted |= Rates[Index] != Wanted;
	}

	Resolved = Authored;
	if (!bAdjusted)
	{
		return true;
	}

	// Keep the group map intact. Only a platform whose inherited value
	// still differs from its resolved rate needs an explicit override.
	if (AlignRate(Source, Frames, Authored.Default, Resolved.Default))
	{
		Resolved.Default = Rates[0];
	}
	for (int32 Index = 0; Index < ModContent::AnimWire::TargetCount; ++Index)
	{
		const FName Platform(ModContent::PerPlatform::Targets[Index].IniName);
		if (Resolved.GetValueForPlatform(Platform) != Rates[Index])
		{
			Resolved.PerPlatform.Add(Platform, Rates[Index]);
		}
	}
	return true;
}
} // namespace Mod::Editor
