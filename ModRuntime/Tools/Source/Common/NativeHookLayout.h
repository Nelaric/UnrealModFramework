// Copyright (c) 2026 Nelaric Contributors
/** @file NativeHookLayout.h */
#pragma once

#include <cstddef>
#include <string_view>

namespace Mod::Tools
{
/// Maps a reflected Hook scalar to its fixed-width C ABI representation.
struct NativeHookScalar
{
	std::string_view Name;
	std::string_view CType;
	std::size_t Size;
};

inline constexpr NativeHookScalar NativeHookScalars[] = {
    {"bool", "uint8_t", 1},    {"int8", "int8_t", 1},   {"uint8", "uint8_t", 1},   {"int16", "int16_t", 2},
    {"uint16", "uint16_t", 2}, {"int32", "int32_t", 4}, {"uint32", "uint32_t", 4}, {"int64", "int64_t", 8},
    {"uint64", "uint64_t", 8}, {"float", "float", 4},   {"double", "double", 8},
};

/// Returns the ABI mapping or null for an unsupported scalar name.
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
