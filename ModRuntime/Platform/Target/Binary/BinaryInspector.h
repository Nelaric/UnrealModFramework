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
	/** @brief Checks the kind and architecture of an open linked image.
	 * @param Stream Borrowed seekable binary stream. Its position may change.
	 * @param Size Exact file size in bytes.
	 * @param Kind Executable or DynamicLibrary.
	 * @param LinkWitness Symbol that must be retained, or empty to skip it.
	 * @param AlternateWitness Accepted fallback when LinkWitness is set.
	 * @throws std::runtime_error if the image fails validation.
	 */
	static void ValidateImage(std::ifstream& Stream, std::uint64_t Size, std::string_view Platform,
	                          std::string_view Architecture, std::string_view Kind, std::string_view LinkWitness,
	                          std::string_view AlternateWitness);
	/// Opens a regular file and checks it using ValidateImage.
	static void ValidateHostBinary(const fs::path& Path, std::string_view Platform, std::string_view Architecture,
	                               std::string_view Kind, std::string_view LinkWitness = {},
	                               std::string_view AlternateWitness = {});
};
} // namespace Mod::BuildTool
