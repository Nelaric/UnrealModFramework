// Copyright (c) 2026 Nelaric Contributors
/** @file GenerationCache.h
 * @brief Skips declaration generation when its inputs are unchanged.
 * @details Part of ModTool's declaration generation.
 */
#pragma once

#include <cstdint>
#include <filesystem>
#include <map>
#include <set>
#include <string>

namespace Mod::HeaderTool
{
namespace fs = std::filesystem;

/// Remembers the digests of generation inputs so an unchanged request costs
/// only a stat per file.
class GenerationCache
{
public:
	/** @brief Loads the stamp stored beside the generated artifacts.
	 * @param Stamp Location of the cache document.
	 */
	explicit GenerationCache(fs::path Stamp);

	/** @brief Reports whether every input still matches the recorded digest.
	 * @param Inputs Files whose contents or timestamps can change the output.
	 * @return True when the previous generation is still valid.
	 * @details Missing or unreadable entries are recomputed instead of trusted.
	 */
	bool Matches(const std::set<fs::path>& Inputs);

	/// Writes the entries visited by Matches for the next invocation.
	void Save();

private:
	/// Recorded identity of one input file.
	struct Entry
	{
		std::int64_t Size = 0;
		std::int64_t Mtime = 0;
		std::string Hash;
	};

	/// Returns the digest for one input, reusing an unchanged entry.
	std::string Digest(const fs::path& Input);

	fs::path Store;
	std::map<std::string, Entry, std::less<>> Entries;
	/// Digests visited by the last Matches call, which are the only ones saved.
	std::map<std::string, std::string, std::less<>> Current;
	std::int64_t TrustedBefore = 0;
	bool bDirty = false;
};
} // namespace Mod::HeaderTool
