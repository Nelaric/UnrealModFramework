// Copyright (c) 2026 Nelaric Contributors
/** @file ModNativeImage.h */
#pragma once

#include "CoreMinimal.h"
#include "GenericPlatform/GenericPlatformFile.h"

namespace Mod::Native
{
/// Bounded reads of packed headers on the supported little-endian hosts.
class FImageFile
{
public:
	/** @brief Opens a bounded view of an existing file handle.
	 * @param InFile Keep this handle alive for the lifetime of the view.
	 */
	explicit FImageFile(IFileHandle& InFile) : File(InFile), Size(FMath::Max<int64>(File.Size(), 0))
	{
	}

	/// A bounded view of a native image inside a larger file.
	FImageFile(IFileHandle& InFile, uint64 Offset, uint64 Bytes) : FImageFile(InFile)
	{
		Size = Contains(Offset, Bytes) ? Bytes : 0;
		Base = Offset;
	}

	/** @brief Tests whether a byte range fits within the file.
	 * @param Offset Start of the range.
	 * @param Bytes Number of bytes in the range.
	 * @return Whether the range is readable.
	 */
	bool Contains(uint64 Offset, uint64 Bytes) const
	{
		return Offset <= Size && Bytes <= Size - Offset;
	}

	/** @brief Reads a bounded range from the file.
	 * @param Offset File offset to read.
	 * @param Out Caller-owned buffer with space for Bytes.
	 * @param Bytes Number of bytes to read.
	 * @return Whether the complete range was read.
	 */
	bool ReadBytes(uint64 Offset, void* Out, uint64 Bytes) const
	{
		return Contains(Offset, Bytes) && File.Seek(static_cast<int64>(Base + Offset)) &&
		       File.Read(static_cast<uint8*>(Out), static_cast<int64>(Bytes));
	}

	/** @brief Reads a fixed-size header value from the file.
	 * @tparam T Plain data type matching the header bytes.
	 * @param Offset File offset of the header value.
	 * @param Out Receives the value.
	 * @return Whether the complete value was read.
	 */
	template <typename T> bool Read(uint64 Offset, T& Out) const
	{
		return ReadBytes(Offset, &Out, sizeof(T));
	}

private:
	IFileHandle& File;
	uint64 Size;
	uint64 Base = 0;
};
} // namespace Mod::Native
