// Copyright (c) 2026 Nelaric Contributors
/** @file SharedLibrary.h */
#pragma once

#include <filesystem>
#include <string_view>

namespace Mod::Platform
{
/**
 * @brief References a library loaded for the lifetime of the tool process.
 * @note LLVM can retain shutdown callbacks and thread-local state after
 * all translation units are released.
 */
class SharedLibrary
{
public:
	/// Loads a library from the supplied path or by its platform name.
	static SharedLibrary Open(const std::filesystem::path& Path, std::string_view DefaultName);
	explicit operator bool() const;
	/// Returns a symbol address or null if an export with that name is absent.
	void* Find(const char* Name) const;

private:
	explicit SharedLibrary(void* Handle);
	void* Handle;
};
} // namespace Mod::Platform
