// Copyright (c) 2026 Nelaric Contributors
/** @file ModNativeLibrary.h */
#pragma once

#include "Containers/UnrealString.h"
#include "ModExtensionABI.h"

namespace Mod::Loader
{
struct FMountedPackage;

/// Keeps native callbacks resident until their World session has drained.
class MODLOADER_API FNativeLibrary final
{
public:
	FNativeLibrary() = default;
	~FNativeLibrary();
	FNativeLibrary(const FNativeLibrary&) = delete;
	FNativeLibrary& operator=(const FNativeLibrary&) = delete;

	/** @brief Acquires the selected extension without registering callbacks.
	 * @param Package Verified package supplied by the loader.
	 * @param Error Failure reason.
	 * @return Registration function, or null on failure.
	 */
	UMF_ExtensionEntryV1 Open(const FMountedPackage& Package, FString& Error);
	/// Whether the callbacks are resident.
	bool IsOpen() const
	{
		return Library != nullptr;
	}
	/// Releases the extension after callback teardown.
	void Close();

private:
	void* Library = nullptr;
};
} // namespace Mod::Loader
