// Copyright (c) 2026 Nelaric Contributors
/** @file SharedLibrary.h */
#pragma once

#include <filesystem>
#include <string_view>

namespace Mod::Platform
{
/** @brief References a library retained for this process lifetime.
 * @details Handles are cached by requested filename. LLVM can retain
 * shutdown callbacks and thread-local state after translation units die.
 */
class SharedLibrary
{
public:
	/** @brief Loads or acquires a cached library handle.
	 * @param Path Explicit native library path, or empty for lookup by name.
	 * @param DefaultName Library basename without a platform suffix.
	 * @return A wrapper that tests false when the library cannot be loaded.
	 */
	static SharedLibrary Open(const std::filesystem::path& Path, std::string_view DefaultName);
	explicit operator bool() const;
	/// Borrows a named symbol address, or returns nullptr when unavailable.
	void* Find(const char* Name) const;

private:
	explicit SharedLibrary(void* Handle);
	void* Handle;
};
} // namespace Mod::Platform
