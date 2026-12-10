// Copyright (c) 2026 Nelaric Contributors
/** @file GeneratedFile.h */
#pragma once

#include <filesystem>
#include <string_view>

namespace Mod::SDKTool
{
namespace fs = std::filesystem;

class GeneratedFile
{
public:
	/**
	 * @brief Atomically writes generated source as UTF-8 with BOM and CRLF.
	 * @pre TextValue uses LF line endings.
	 */
	static void WriteSource(const fs::path& File, std::string_view TextValue);
};
} // namespace Mod::SDKTool
