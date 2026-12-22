// Copyright (c) 2026 Nelaric Contributors
/** @file ModPerPlatformBuilder.cpp
 * @brief Selects a validated scalar without accessing editor platform
 * interfaces.
 */
#include "ModPerPlatformBuilder.h"

#include "ModPerPlatformProperty.h"

namespace ModContent
{
bool BuildPerPlatform(const FResourceSlot& Slot, const FModPlatformProfile& Profile, FResourceArtifact& Out,
                      FString& Error)
{
	const int32 Size = PerPlatform::NativeSize(Slot);
	if (!Size)
	{
		Error = TEXT("Malformed per-platform property alternatives.");
		return false;
	}

	const int32 Width = Size - 4;
	int32 Offset = 1;
	for (const PerPlatform::FTarget& Target : PerPlatform::Targets)
	{
		if (Profile.Platform.Equals(Target.Platform, ESearchCase::CaseSensitive))
		{
			FResourceArtifact Result;
			Result.Bytes.AddZeroed(4);
			Result.Bytes[0] = 1; // UE archives store bCooked as a four-byte little-endian boolean.
			Result.Bytes.Append(Slot.Input.GetData() + Offset, Width);
			Out = MoveTemp(Result);
			return true;
		}
		Offset += Width;
	}
	Error = TEXT("No per-platform property value for game target ") + Profile.Platform;
	return false;
}
} // namespace ModContent
