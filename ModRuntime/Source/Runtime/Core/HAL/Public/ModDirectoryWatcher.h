// Copyright (c) 2026 Nelaric Contributors
/** @file ModDirectoryWatcher.h
 * @brief Reports filesystem changes observed by the runtime HAL.
 * @details Part of the HAL module.
 */
#pragma once

#include "Containers/Set.h"
#include "Containers/UnrealString.h"
#include "Templates/UniquePtr.h"

/// Platform filesystem services used by the runtime modules.
namespace Mod::IO
{
/** @brief Reports a batch of changes to a physical directory.
 * @details The batch may be incomplete. Enumerate the directory whenever
 * bRescan is true to recover the current state.
 */
struct FDirectoryChanges
{
	/// Distinct changed child names relative to the watched directory.
	TSet<FString> Names;
	/// Whether the caller must enumerate the directory to recover state.
	bool bRescan = false;
};

/** @brief Polls for changes to direct children of a physical directory.
 * @par Threading
 * Access and destroy a watch on the same thread.
 */
class HAL_API FDirectoryWatcher final
{
public:
	/// Starts inactive with no native registration.
	FDirectoryWatcher();

	/// Stops the registration before releasing its native resources.
	~FDirectoryWatcher();

	/** @brief Replaces the watch and discards any pending changes.
	 * @param Directory Absolute path of an existing physical directory.
	 * @return True when the native registration starts.
	 * @post A failed start leaves the watch inactive.
	 */
	bool Start(const FString& Directory);

	/// Stops the watch and discards pending changes.
	void Stop();

	/** @brief Reads a batch without waiting for new notifications.
	 * @return The next batch, or an empty batch when inactive.
	 */
	FDirectoryChanges ReadChanges();

	/** @brief Whether the watch is active. A read can deactivate it.
	 * @return True while a native watch registration is active.
	 */
	bool IsActive() const;

private:
	struct FNativeWatch;
	/// Owns the platform registration until the watch stops.
	TUniquePtr<FNativeWatch> Native;
};
} // namespace Mod::IO
