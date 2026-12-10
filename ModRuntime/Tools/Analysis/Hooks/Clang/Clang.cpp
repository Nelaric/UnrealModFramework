// Copyright (c) 2026 Nelaric Contributors
#include "Clang.h"

#include <clang-c/Index.h>
#include <filesystem>
#include <string>

namespace Mod::SourceTool
{
Clang::Clang(const std::filesystem::path& Path) : Library(Platform::SharedLibrary::Open(Path, "libclang"))
{
}

std::string Clang::String(CXString Value) const
{
	const char* Text = clang_getCString(Value);
	const std::string Result = Text ? Text : "";
	clang_disposeString(Value);
	return Result;
}
} // namespace Mod::SourceTool
