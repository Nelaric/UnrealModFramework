// Copyright (c) 2026 Nelaric Contributors
/** @file ArchiveInspector.h
 * @brief Inspects native archives used as host build evidence.
 * @details Part of ModTool's host build tools.
 */
#pragma once

#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace Mod::BuildTool
{
namespace fs = std::filesystem;

/// Verifies that a host archive can satisfy its native link contract.
class ArchiveInspector
{
public:
	/** @brief Validates a regular static archive for the requested target.
	 * @param RequiredSymbols Nonempty list of names expected in the index.
	 * @throws std::runtime_error if the archive lacks target-native objects
	 * or entries for any required symbol.
	 * @param Path Filesystem path supplied as path for the archive inspector.
	 * @param Platform Target platform used to select compatible artifacts.
	 * @param Architecture CPU architecture that the selected build targets.
	 */
	static void ValidateHostArchive(const fs::path& Path, std::string_view Platform, std::string_view Architecture,
	                                const std::vector<std::string>& RequiredSymbols);
};
} // namespace Mod::BuildTool
