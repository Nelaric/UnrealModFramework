// Copyright (c) 2026 Nelaric Contributors
/** @file BuildLock.h */
#pragma once

#include <cstdint>
#include <filesystem>
#include <string_view>

namespace Mod::BuildTool
{
namespace fs = std::filesystem;

/** @brief Holds an exclusive writer lock for a filesystem output.
 * @par Lifetime
 * The OS releases the lock when the handle or process exits. On POSIX
 * the lock sidecar can remain on disk after the owner has left.
 */
class BuildLock
{
public:
	/// Claims the default lock sidecar, failing immediately on contention.
	explicit BuildLock(const fs::path& Output);
	/// Uses a lock path with the given suffix.
	BuildLock(const fs::path& Output, std::string_view Suffix);
	/// Releases the operating-system lock.
	~BuildLock();
	BuildLock(const BuildLock&) = delete;
	BuildLock& operator=(const BuildLock&) = delete;

private:
	std::intptr_t Handle = -1;
};
} // namespace Mod::BuildTool
