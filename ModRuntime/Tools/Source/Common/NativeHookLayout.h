// Copyright (c) 2026 Nelaric Contributors
/** @file NativeHookLayout.h
 * @brief Defines the layout shared by generated native Hook bindings.
 * @details Part of ModTool's shared native utilities.
 */
#pragma once

#include <cstddef>
#include <string_view>

namespace Mod::Tools
{
/// Maps a reflected Hook scalar to its fixed-width C ABI representation.
struct NativeHookScalar
{
	/** @brief Name by which this record is identified in ModTool's shared native
	 * utilities.
	 */
	std::string_view Name;
	/// Records the c type selected for the native hook scalar.
	std::string_view CType;
	/// Records the size selected for the native hook scalar.
	std::size_t Size;
};

/** @brief Records the native hook scalars selected for ModTool's shared native
 * utilities.
 */
inline constexpr NativeHookScalar NativeHookScalars[] = {
    {"bool", "uint8_t", 1},    {"int8", "int8_t", 1},   {"uint8", "uint8_t", 1},   {"int16", "int16_t", 2},
    {"uint16", "uint16_t", 2}, {"int32", "int32_t", 4}, {"uint32", "uint32_t", 4}, {"int64", "int64_t", 8},
    {"uint64", "uint64_t", 8}, {"float", "float", 4},   {"double", "double", 8},
};

/** @brief Returns the ABI mapping or null for an unsupported scalar name.
 * @param Name Name supplied for the current operation.
 * @return The native hook scalar, or nullptr if unavailable.
 */
constexpr const NativeHookScalar* FindNativeHookScalar(std::string_view Name)
{
	for (const auto& Type : NativeHookScalars)
	{
		if (Type.Name == Name)
		{
			return &Type;
		}
	}
	return nullptr;
}
} // namespace Mod::Tools
