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

	/** @brief Checks a linked PE, ELF, or thin Mach-O image's kind and
	 * architecture.
	 * @param Path Filesystem path supplied as path for the binary inspector.
	 * @param Platform Target platform used to select compatible artifacts.
	 * @param Architecture CPU architecture that the selected build targets.
	 * @param Kind Kind supplied for the current operation.
	 * @param LinkWitness Link witness supplied for the current operation.
	 */
	static void ValidateHostBinary(const fs::path& Path, std::string_view Platform, std::string_view Architecture,
	                               std::string_view Kind, std::string_view LinkWitness = {});
};
} // namespace Mod::BuildTool
