// Copyright (c) 2026 Nelaric Contributors
/** @file BuildLock.h
 * @brief Serializes access to an output location during a host build.
 * @details Part of ModTool's platform adapters.
 */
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
	/** @brief Claims the default lock sidecar, failing immediately on contention.
	 * @param Output Destination for the path.
	 */
	explicit BuildLock(const fs::path& Output);
	/** @brief Uses a lock path with the given suffix.
	 * @param Output Destination for the path.
	 * @param Suffix Suffix supplied for the current operation.
	 */
	BuildLock(const fs::path& Output, std::string_view Suffix);
	/// Releases the operating-system lock.
	~BuildLock();
	/// Initializes a build lock for the native host tools.
	BuildLock(const BuildLock&) = delete;
	/** @brief Assigns the state of another build lock.
	 * @return Reference to the operator.
	 */
	BuildLock& operator=(const BuildLock&) = delete;

private:
	/// Records the handle selected for the build lock.
	std::intptr_t Handle = -1;
};
} // namespace Mod::BuildTool
