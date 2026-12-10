// Copyright (c) 2026 Nelaric Contributors
#include "SharedLibrary.h"

#include <map>
#include <mutex>
#include <string>

#ifdef _WIN32
#include <Windows.h>
#else
#include <dlfcn.h>
#endif

namespace Mod::Platform
{
namespace fs = std::filesystem;

SharedLibrary::SharedLibrary(void* Handle) : Handle(Handle)
{
}

SharedLibrary SharedLibrary::Open(const fs::path& Path, std::string_view DefaultName)
{
#ifdef _WIN32
	constexpr auto Extension = ".dll";
#elif defined(__APPLE__)
	constexpr auto Extension = ".dylib";
#else
	constexpr auto Extension = ".so";
#endif
	const auto Filename = Path.empty() ? fs::path(std::string(DefaultName) + Extension) : Path;
	static std::mutex Mutex;
	static std::map<fs::path, void*> Libraries;
	// LOCKING: Preserve one cache entry per filename across concurrent
	// opens, including the platform load and cache insertion.
	const std::lock_guard Guard(Mutex);
	if (const auto Existing = Libraries.find(Filename); Existing != Libraries.end())
	{
		return SharedLibrary(Existing->second);
	}
#ifdef _WIN32
	void* Handle = LoadLibraryW(Filename.c_str());
#else
	void* Handle = dlopen(Filename.c_str(), RTLD_NOW | RTLD_LOCAL);
#endif
	if (Handle)
	{
		Libraries.emplace(Filename, Handle);
	}
	return SharedLibrary(Handle);
}

SharedLibrary::operator bool() const
{
	return Handle != nullptr;
}

void* SharedLibrary::Find(const char* Name) const
{
	if (!Handle)
	{
		return nullptr;
	}
#ifdef _WIN32
	return reinterpret_cast<void*>(GetProcAddress(static_cast<HMODULE>(Handle), Name));
#else
	return dlsym(Handle, Name);
#endif
}
} // namespace Mod::Platform
