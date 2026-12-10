// Copyright (c) 2026 Nelaric Contributors
/** @file ArchiveReader.h
 * @brief Reads archive members for native host verification.
 * @details Part of ModTool's host build tools.
 */
#pragma once

#include <cstddef>
#include <cstdint>
#include <set>
#include <string>
#include <string_view>

namespace Mod::BuildTool
{
/// Reads archive indexes and checks that member objects match the target.
class ArchiveReader
{
public:
	/** @brief Parses the size for the archive reader.
	 * @param Text Text supplied for the current operation.
	 * @return Size value produced by the operation.
	 */
	static std::size_t ParseSize(std::string_view Text);
	/** @brief Reads the unix index used by the archive reader.
	 * @param Data Text supplied to the archive reader.
	 * @param Width Width supplied for the current operation.
	 * @param Symbols Symbols supplied for the current operation.
	 */
	static void ReadUnixIndex(std::string_view Data, std::size_t Width, std::set<std::string>& Symbols);
	/** @brief Reads the bsd index used by the archive reader.
	 * @param Data Text supplied to the archive reader.
	 * @param bWide Whether to apply the wide behavior.
	 * @param Symbols Symbols supplied for the current operation.
	 */
	static void ReadBsdIndex(std::string_view Data, bool bWide, std::set<std::string>& Symbols);
	/** @brief Checks the object for the archive reader.
	 * @param Data Text supplied to the archive reader.
	 * @param Platform Target platform used to select compatible artifacts.
	 * @param Architecture CPU architecture that the selected build targets.
	 */
	static void CheckObject(std::string_view Data, std::string_view Platform, std::string_view Architecture);

private:
	/** @brief Reads the integer used by the archive reader.
	 * @param Bytes Byte contents consumed by the operation.
	 * @param Offset Offset supplied for the current operation.
	 * @param Width Width supplied for the current operation.
	 * @param bBigEndian Whether to apply the big endian behavior.
	 * @return Uint 64 t result for integer.
	 */
	static std::uint64_t ReadInteger(std::string_view Bytes, std::size_t Offset, std::size_t Width, bool bBigEndian);
	/** @brief Reads the symbols used by the archive reader.
	 * @param Strings Strings supplied for the current operation.
	 * @param Count Count supplied for the current operation.
	 * @param Symbols Symbols supplied for the current operation.
	 */
	static void ReadSymbols(std::string_view Strings, std::size_t Count, std::set<std::string>& Symbols);
};
} // namespace Mod::BuildTool
