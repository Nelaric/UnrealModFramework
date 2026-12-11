// Copyright (c) 2026 Nelaric Contributors
/** @file Hash.h
 * @brief Fingerprints inputs used for declaration generation.
 * @details Part of ModTool's declaration analysis.
 */
#pragma once

#include <filesystem>
#include <string>
#include <string_view>

namespace Mod::HeaderTool
{
namespace fs = std::filesystem;

/// Fingerprints inputs used for declaration generation.
class Hash
{
public:
	/** @brief Returns the lowercase SHA-256 digest of exact bytes.
	 * @param Bytes Byte contents consumed by the operation.
	 * @return Text result for hash bytes.
	 */
	static std::string HashBytes(std::string_view Bytes);
	/** @brief Returns the SHA-256 digest of a regular file without text
	 * conversion.
	 * @param Path Filesystem path supplied as path for the hash.
	 * @return Text result for hash file.
	 */
	static std::string HashFile(const fs::path& Path);
	/** @brief Requires a canonical lowercase SHA-256 digest.
	 * @param Digest Digest supplied for the current operation.
	 * @param Field Field supplied for the current operation.
	 */
	static void RequireDigest(std::string_view Digest, std::string_view Field);
};
} // namespace Mod::HeaderTool
