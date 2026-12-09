// Copyright (c) 2026 Nelaric Contributors
/** @file BinaryInspector.h */
#pragma once

#include <cstdint>
#include <filesystem>
#include <iosfwd>
#include <string_view>

namespace Mod::BuildTool
{
namespace fs = std::filesystem;

class BinaryInspector
{
public:
	/// Checks a linked PE, ELF, or Mach-O image already open for reading.
	static void ValidateImage(std::ifstream& Stream, std::uint64_t Size, std::string_view Platform,
	                          std::string_view Architecture, std::string_view Kind, std::string_view LinkWitness,
	                          std::string_view AlternateWitness);
	/// Checks a linked PE, ELF, or thin Mach-O image's kind and architecture.
	static void ValidateHostBinary(const fs::path& Path, std::string_view Platform, std::string_view Architecture,
	                               std::string_view Kind, std::string_view LinkWitness = {},
	                               std::string_view AlternateWitness = {});
};
} // namespace Mod::BuildTool
