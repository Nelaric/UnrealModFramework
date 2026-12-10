// Copyright (c) 2026 Nelaric Contributors
/** @file ModNativeImage.h
 * @brief Stages and opens the runtime image of a native Mod.
 * @details Part of the ModLoader module.
 */
#pragma once

#include "CoreMinimal.h"
#include "GenericPlatform/GenericPlatformFile.h"

/// Provides the native interface used by Mod binaries.
namespace Mod::Native
{
/** @brief A borrowed file window for native image validation.
 * @details Offsets are relative to this window. Header reads interpret
 * the bytes using the caller's native structure layout.
 *
 * @par Threading
 * Serialize reads through the same file handle. Each read seeks it.
 */
class FImageFile
{
public:
	/** @brief Opens a bounded view of an existing file handle.
	 * @param InFile Keep this handle alive for the lifetime of the view.
	 */
	explicit FImageFile(IFileHandle& InFile) : File(InFile), Size(FMath::Max<int64>(File.Size(), 0))
	{
	}

	/** @brief Bounds a view to a native image inside a larger file.
	 * @param InFile Borrowed handle that must outlive the view.
	 * @param Offset Image start in bytes from the beginning of the file.
	 * @param Bytes Length of the image window in bytes.
	 * @details An out-of-bounds window has zero length.
	 */
	FImageFile(IFileHandle& InFile, uint64 Offset, uint64 Bytes) : FImageFile(InFile)
	{
		Size = Contains(Offset, Bytes) ? Bytes : 0;
		Base = Offset;
	}

	/** @brief Tests whether a byte range fits within the image window.
	 * @param Offset Start of the range relative to the window.
	 * @param Bytes Number of bytes in the range.
	 * @return Whether the range fits within the window.
	 */
	bool Contains(uint64 Offset, uint64 Bytes) const
	{
		return Offset <= Size && Bytes <= Size - Offset;
	}

	/** @brief Reads a bounded range from the file.
	 * @param Offset Byte offset relative to the window.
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
	 * @param Offset Byte offset of the header relative to the window.
	 * @param Out Receives the value.
	 * @return Whether the complete value was read.
	 */
	template <typename T> bool Read(uint64 Offset, T& Out) const
	{
		return ReadBytes(Offset, &Out, sizeof(T));
	}

private:
	/// Filesystem location for file used by the image file.
	IFileHandle& File;
	/// Records the size selected for the image file.
	uint64 Size;
	/// Base used to resolve paths or positions for this operation.
	uint64 Base = 0;
};
} // namespace Mod::Native
