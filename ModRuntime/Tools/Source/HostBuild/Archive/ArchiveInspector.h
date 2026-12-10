// Copyright (c) 2026 Nelaric Contributors
/** @file ArchiveInspector.h */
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
	 */
	static void ValidateHostArchive(const fs::path& Path, std::string_view Platform, std::string_view Architecture,
	                                const std::vector<std::string>& RequiredSymbols);
};
} // namespace Mod::BuildTool
