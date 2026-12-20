// Copyright (c) 2026 Nelaric Contributors
/** @file ModVectorFieldFormat.h
 * @brief Defines static vector grids shared by the SDK and game.
 */
#pragma once

#include "ModPortableContent.h"

/// A volume contains X-major rows of four binary16 components per cell.
namespace ModContent::VectorField
{
/// Engine class and resource marker for static vector fields.
inline constexpr TCHAR Kind[] = TEXT("VectorFieldStatic");
/// The first revision carries dimensions, CPU policy and the full grid.
inline constexpr uint32 Version = 1;
/// The three vector components and the fourth texture lane.
inline constexpr int32 CellBytes = 8;

/// Describes the device-independent input to UE's volume texture.
struct MODCONTENTFORMAT_API FGrid
{
	/// Positive extents in source order.
	FIntVector Size = FIntVector::ZeroValue;
	/// Whether UE also builds its platform-specific CPU sampling array.
	uint32 CPUAccess = 0;

	/** @brief Transfers the fixed fields before the sample array.
	 * @param Ar Reader or writer for the resource input.
	 */
	void Serialize(FArchive& Ar);

	/** @brief Computes the payload length within the resource budget.
	 * @return Byte count, or zero for an invalid or oversized grid.
	 */
	int32 DataSize() const;
};

/** @brief Borrows a complete grid without allocating its sample array.
 * @param Slot External dependency-free resource for one field.
 * @param Grid Receives the checked dimensions and CPU policy.
 * @param Samples Receives the complete volume without its header.
 * @return True when the version, dimensions and data length agree.
 */
MODCONTENTFORMAT_API bool Read(const FResourceSlot& Slot, FGrid& Grid, TConstArrayView<uint8>& Samples);
} // namespace ModContent::VectorField
