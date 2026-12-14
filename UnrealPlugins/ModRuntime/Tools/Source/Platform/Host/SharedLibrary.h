// Copyright (c) 2026 Nelaric Contributors
/** @file SharedLibrary.h
 * @brief Loads and resolves symbols in process-retained libraries.
 * @details Part of ModTool's platform adapters.
 */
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
	/// Reports whether the shared library can be used.
	explicit operator bool() const;
	/** @brief Borrows a named symbol address, or returns nullptr when unavailable.
	 * @param Name Null-terminated name of the exported symbol.
	 * @return Borrowed symbol address, or nullptr when lookup fails.
	 */
	void* Find(const char* Name) const;

private:
	/** @brief References a handle retained by the process-level cache.
	 * @param Handle The cached library handle, or nullptr after a failed load.
	 */
	explicit SharedLibrary(void* Handle);
	/// Native loader handle retained by the cache.
	void* Handle;
};
} // namespace Mod::Platform
