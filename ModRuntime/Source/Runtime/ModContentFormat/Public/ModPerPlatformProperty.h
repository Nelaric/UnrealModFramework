// Copyright (c) 2026 Nelaric Contributors
/** @file ModPerPlatformProperty.h
 * @brief Shared frame for UE per-platform scalars in tagged property
 * streams.
 * @details A one-byte type precedes a packed little-endian value per
 * supported game target.
 */
#pragma once

#include "ModPortableContent.h"

/** @brief Version-one logical sizes and value order used by validators,
 * compilers and builders.
 */
namespace ModContent::PerPlatform
{
/// Identifier used in the resource registry.
inline constexpr TCHAR Kind[] = TEXT("PerPlatform");
/** @brief Revision of the fixed-width scalar matrix. Changing its platform
 * order requires a new revision.
 */
inline constexpr uint32 Version = 1;

/// Primitive value following UE's four-byte cooked flag.
enum class EType : uint8
{
	Int = 1,  ///< Signed 32-bit integer.
	Float,    ///< Finite binary32 value.
	Bool,     ///< One 32-bit boolean.
	FrameRate ///< Rational frame rate.
};

/// Both names of a supported game platform.
struct FTarget
{
	/// UBT target as recorded in the running game's profile.
	const TCHAR* Platform;
	/// Name used to look up author overrides and UE platform groups.
	const TCHAR* IniName;
};

/** @brief Entries in wire order. This array identifies values, not available
 * local toolchains.
 */
inline constexpr FTarget Targets[] = {{TEXT("Win64"), TEXT("Windows")},
                                      {TEXT("Linux"), TEXT("Linux")},
                                      {TEXT("Mac"), TEXT("Mac")},
                                      {TEXT("IOS"), TEXT("IOS")},
                                      {TEXT("Android"), TEXT("Android")}};

/** @brief Checks a complete override matrix and reports its native width.
 * @param Slot Untrusted resource descriptor from the portable graph.
 * @validation Requires an exact known frame, no dependencies and legal
 * values for every platform.
 * @return Number of bytes after specialization, including the cooked flag,
 * or zero on invalid input.
 */
inline int32 NativeSize(const FResourceSlot& Slot)
{
	static_assert(PLATFORM_LITTLE_ENDIAN);
	if (!Slot.Kind.Equals(Kind, ESearchCase::CaseSensitive) || Slot.Version != Version ||
	    !Slot.Dependencies.IsEmpty() || Slot.Input.IsEmpty())
	{
		return 0;
	}

	const EType Type = static_cast<EType>(Slot.Input[0]);
	const int32 Width = Type == EType::FrameRate ? 8 : 4;
	if (Type < EType::Int || Type > EType::FrameRate ||
	    Slot.Input.Num() != 1 + static_cast<int32>(UE_ARRAY_COUNT(Targets)) * Width)
	{
		return 0;
	}
	for (int32 Offset = 1; Offset < Slot.Input.Num(); Offset += Width)
	{
		const uint8* Value = Slot.Input.GetData() + Offset;
		if ((Type == EType::Float && !FMath::IsFinite(FPlatformMemory::ReadUnaligned<float>(Value))) ||
		    (Type == EType::Bool && FPlatformMemory::ReadUnaligned<uint32>(Value) > 1) ||
		    (Type == EType::FrameRate && (FPlatformMemory::ReadUnaligned<int32>(Value) < 0 ||
		                                  FPlatformMemory::ReadUnaligned<int32>(Value + 4) <= 0)))
		{
			return 0;
		}
	}
	return 4 + Width;
}
} // namespace ModContent::PerPlatform
