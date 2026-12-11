// Copyright (c) 2026 Nelaric Contributors
#include "ModNativeLibrary.h"

#include "Containers/StringConv.h"
#include "HAL/PlatformProcess.h"
#include "ModPackageArchive.h"

#if PLATFORM_WINDOWS
#include "Windows/WindowsHWrapper.h"
#elif PLATFORM_LINUX || PLATFORM_MAC
#include <dlfcn.h>
#endif

namespace Mod::Loader
{
FNativeLibrary::~FNativeLibrary()
{
	Close();
}

FNativeEntries FNativeLibrary::Open(const FMountedPackage& Package, FString& Error)
{
	if (Library)
	{
		Error = TEXT("This native extension is already in use.");
		return {};
	}
	// SECURITY: Recheck the extracted image against the admitted package
	// before requesting a native loader handle.
	if (!Private::VerifyNativeExtension(Package))
	{
		Error = Package.ModId + TEXT(": the extracted native extension no longer matches its package.");
		return {};
	}
	FNativeEntries Entries;
#if PLATFORM_WINDOWS
	Library = ::LoadLibraryExW(*Package.NativeCode->Path, nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
	if (!Library)
	{
		Error = FString::Printf(TEXT("%s: could not load the native extension (Windows error %lu)."), *Package.ModId,
		                        ::GetLastError());
		return {};
	}
	Entries.V1 = reinterpret_cast<UMF_ExtensionEntryV1>(
	    FPlatformProcess::GetDllExport(Library, TEXT("UMF_RegisterExtensionsV1")));
	Entries.V2 = reinterpret_cast<UMF_ExtensionEntryV2>(
	    FPlatformProcess::GetDllExport(Library, TEXT("UMF_RegisterExtensionsV2")));
	Entries.GameInstance = reinterpret_cast<UMF_GameInstanceEntryV1>(
	    FPlatformProcess::GetDllExport(Library, TEXT("UMF_OpenGameInstanceV1")));
#elif PLATFORM_LINUX || PLATFORM_MAC
	const FTCHARToUTF8 LibraryPath(*Package.NativeCode->Path);
#if PLATFORM_MAC
	Library = ::dlopen(LibraryPath.Get(), RTLD_NOW | RTLD_LOCAL | RTLD_FIRST);
#else
	Library = ::dlopen(LibraryPath.Get(), RTLD_NOW | RTLD_LOCAL);
#endif
	if (!Library)
	{
		const ANSICHAR* Detail = ::dlerror();
		Error = Package.ModId + TEXT(": could not load the native extension.");
		if (Detail)
		{
			Error += FString(TEXT(" ")) + UTF8_TO_TCHAR(Detail);
		}
		return {};
	}
	Entries.V1 = reinterpret_cast<UMF_ExtensionEntryV1>(::dlsym(Library, UMF_EXTENSION_ENTRY));
	Entries.V2 = reinterpret_cast<UMF_ExtensionEntryV2>(::dlsym(Library, UMF_NATIVE_SDK_ENTRY));
	Entries.GameInstance = reinterpret_cast<UMF_GameInstanceEntryV1>(::dlsym(Library, UMF_GAME_INSTANCE_ENTRY));
#endif
	if (!Entries.V1 && !Entries.V2 && !Entries.GameInstance)
	{
		Error = Package.ModId + TEXT(": missing a supported native registration entry point.");
		Close();
	}
	return Entries;
}

void FNativeLibrary::Close()
{
	if (!Library)
	{
		return;
	}
#if PLATFORM_WINDOWS
	FPlatformProcess::FreeDllHandle(Library);
#elif PLATFORM_LINUX || PLATFORM_MAC
	::dlclose(Library);
#endif
	Library = nullptr;
}
} // namespace Mod::Loader
