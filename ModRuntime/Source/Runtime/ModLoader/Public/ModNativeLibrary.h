// Copyright (c) 2026 Nelaric Contributors
/** @file ModNativeLibrary.h
 * @brief Wraps ownership and use of a loaded native Mod library.
 * @details Part of the ModLoader module.
 */
#pragma once

#include "Containers/UnrealString.h"
#include "ModExtensionABI.h"

namespace Mod::Loader
{
struct FMountedPackage;

/** @brief Borrowed registration entries in one verified image.
 * @par Lifetime
 * The addresses are callable only while the owning library is open.
 */
struct FNativeEntries
{
	/// V1 registration export, or nullptr when the image omits it.
	UMF_ExtensionEntryV1 V1 = nullptr;
	/// V2 registration export, or nullptr when the image omits it.
	UMF_ExtensionEntryV2 V2 = nullptr;
	/// GameInstance lifecycle export, or nullptr for a World-only image.
	UMF_GameInstanceEntryV1 GameInstance = nullptr;
};

/** @brief Owns one verified native extension image.
 * @par Lifecycle
 * The session owner drains callbacks and calls its teardown entry before
 * closing or destroying the library. Closing releases the loader handle.
 */
class MODLOADER_API FNativeLibrary final
{
public:
	/// Starts without a loaded extension.
	FNativeLibrary() = default;
	/// Releases the library after the owner has torn down the session.
	~FNativeLibrary();
	/// Library ownership cannot be copied.
	FNativeLibrary(const FNativeLibrary&) = delete;
	/** @brief Library ownership cannot be reassigned by copying.
	 * @return Reference to the operator.
	 */
	FNativeLibrary& operator=(const FNativeLibrary&) = delete;

	/** @brief Revalidates and opens the native image for a package.
	 * @param Package Admitted package supplied by the loader.
	 * @param Error Diagnostic set when opening fails.
	 * @return Available borrowed registration entries, all null on failure.
	 * @details An already open image causes the call to fail. Registration
	 * is the responsibility of the caller.
	 */
	FNativeEntries Open(const FMountedPackage& Package, FString& Error);
	/** @brief Whether this instance owns a loaded image.
	 * @return True when the library is available.
	 */
	bool IsOpen() const
	{
		return Library != nullptr;
	}
	/// Releases the handle after session teardown and invalidates entries.
	void Close();

private:
	/// Address of the library accessed through the native library.
	void* Library = nullptr;
};
} // namespace Mod::Loader
