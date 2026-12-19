// Copyright (c) 2026 Nelaric Contributors
/** @file BinaryInspector.h
 * @brief Identifies supported binary formats and target architectures.
 * @details Part of ModTool's platform adapters.
 */
#pragma once

#include <filesystem>
#include <string_view>

namespace Mod::BuildTool
{
namespace fs = std::filesystem;

/// Checks native link outputs against a target architecture and kind.
class BinaryInspector
{
public:
	/** @brief Resolves the native image of a UBT launch product.
	 * @param Product Absolute path to the product in the receipt.
	 * @param Platform Canonical UBT platform.
	 * @return The file itself or the main executable in an Apple bundle.
	 * @throws std::runtime_error If a bundle has no matching executable
	 * or if the path resolves outside the bundle.
	 */
	static fs::path LaunchImage(const fs::path& Product, std::string_view Platform);

	/** @brief Checks a linked PE, ELF or thin Mach-O native image.
	 * @param Path Path to the linked image, outside any container.
	 * @param Platform UBT platform selecting the binary format.
	 * @param Architecture Canonical CPU name for the target.
	 * @param Kind Executable or DynamicLibrary, as resolved by UBT.
	 * @param LinkWitness Required function symbol, empty to skip.
	 * @throws std::runtime_error If the image cannot be read or its
	 * identity or witness does not match the selected target.
	 */
	static void ValidateHostBinary(const fs::path& Path, std::string_view Platform, std::string_view Architecture,
	                               std::string_view Kind, std::string_view LinkWitness = {});
};
} // namespace Mod::BuildTool
