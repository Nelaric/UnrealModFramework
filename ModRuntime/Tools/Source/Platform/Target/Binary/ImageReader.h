// Copyright (c) 2026 Nelaric Contributors
/** @file ImageReader.h
 * @brief Reads image records required for target binary inspection.
 * @details Part of ModTool's platform adapters.
 */
#pragma once

#include <cstddef>
#include <cstdint>
#include <fstream>
#include <string>
#include <string_view>

namespace Mod::BuildTool
{
/// Reads executable headers and finds defined symbols for native linking.
class ImageReader
{
public:
	/** @brief Reads an exact binary range or throws if it cannot be read.
	 * @param Stream Stream supplied for the current operation.
	 * @param Offset Offset supplied for the current operation.
	 * @param Size Size supplied for the current operation.
	 * @return Text result for header.
	 */
	static std::string ReadHeader(std::ifstream& Stream, std::uint64_t Offset, std::size_t Size);
	/** @brief Returns the integer associated with the image reader.
	 * @param Bytes Byte contents consumed by the operation.
	 * @param Offset Offset supplied for the current operation.
	 * @param Width Width supplied for the current operation.
	 * @return Uint 32 t result for integer.
	 */
	static std::uint32_t Integer(std::string_view Bytes, std::size_t Offset, std::size_t Width);
	/** @brief Handles require PE export for the image reader.
	 * @param Stream Stream supplied for the current operation.
	 * @param PeOffset PE offset supplied for the current operation.
	 * @param Header Header supplied for the current operation.
	 * @param Name Name supplied for the current operation.
	 */
	static void RequirePeExport(std::ifstream& Stream, std::uint64_t PeOffset, std::string_view Header,
	                            std::string_view Name);
	/** @brief Reports whether the current value is ELF executable.
	 * @param Stream Stream supplied for the current operation.
	 * @param Header Header supplied for the current operation.
	 * @param FileSize File size supplied for the current operation.
	 * @param RequireAndroid Whether the NDK identification note must be present.
	 * @return True when the ELF executable condition holds.
	 */
	static bool IsElfExecutable(std::ifstream& Stream, std::string_view Header, std::uint64_t FileSize,
	                            bool RequireAndroid);

	/** @brief Requires a Mach-O image targeting an iPhoneOS device.
	 * @param Stream Seekable binary input containing the complete image.
	 * @param Header Borrowed 64-bit Mach-O header with load command counts.
	 * @param Size Total length of the image in bytes.
	 * @details Accepts LC_BUILD_VERSION with PLATFORM_IOS or the legacy
	 * LC_VERSION_MIN_IPHONEOS command.
	 * @throws std::runtime_error On malformed or truncated commands or a
	 * missing device target, including simulator and macOS images.
	 */
	static void RequireIOSDevice(std::ifstream& Stream, std::string_view Header, std::uint64_t Size);

	/** @brief Verifies that the required symbol is present in the ELF image.
	 * @param Stream Stream supplied for the current operation.
	 * @param Header Header supplied for the current operation.
	 * @param Size Size supplied for the current operation.
	 * @param Name Name supplied for the current operation.
	 * @param AllowLocal Whether UE may have localized a mobile link witness.
	 */
	static void RequireElfSymbol(std::ifstream& Stream, std::string_view Header, std::uint64_t Size,
	                             std::string_view Name, bool AllowLocal);
	/** @brief Handles require mach symbol for the image reader.
	 * @param Stream Stream supplied for the current operation.
	 * @param Header Header supplied for the current operation.
	 * @param Size Size supplied for the current operation.
	 * @param Name Name supplied for the current operation.
	 * @param AllowLocal Whether UE may have localized a mobile link witness.
	 */
	static void RequireMachSymbol(std::ifstream& Stream, std::string_view Header, std::uint64_t Size,
	                              std::string_view Name, bool AllowLocal);

private:
	/** @brief Handles wide integer for the image reader.
	 * @param Bytes Byte contents consumed by the operation.
	 * @param Offset Offset supplied for the current operation.
	 * @return Uint 64 t result for wide integer.
	 */
	static std::uint64_t WideInteger(std::string_view Bytes, std::size_t Offset);
};
} // namespace Mod::BuildTool
