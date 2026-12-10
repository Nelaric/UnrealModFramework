// Copyright (c) 2026 Nelaric Contributors
#pragma once

#include <filesystem>
#include <string_view>

namespace Mod::Platform
{
/// References a library loaded once for this process. LLVM retains shutdown
/// callbacks and thread-local state after all translation units are released.
class SharedLibrary
{
public:
	static SharedLibrary Open(const std::filesystem::path& Path, std::string_view DefaultName);
	explicit operator bool() const;
	void* Find(const char* Name) const;

private:
	explicit SharedLibrary(void* Handle);
	void* Handle;
};
} // namespace Mod::Platform
