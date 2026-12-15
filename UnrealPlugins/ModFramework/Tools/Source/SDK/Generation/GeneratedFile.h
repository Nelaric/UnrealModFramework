// Copyright (c) 2026 Nelaric Contributors
/** @file GeneratedFile.h
 * @brief Describes one generated file in the SDK output.
 * @details Part of ModTool's SDK generation and packaging.
 */
#pragma once

#include <filesystem>
#include <string_view>

namespace Mod::SDKTool
{
namespace fs = std::filesystem;

/// Describes one generated file in the SDK output.
class GeneratedFile
{
public:
	/**
	 * @brief Atomically writes generated source as UTF-8 with BOM and CRLF.
	 * @pre TextValue uses LF line endings.
	 * @param File Filesystem path supplied as file for the generated file.
	 * @param TextValue Text value supplied for the current operation.
	 */
	static void WriteSource(const fs::path& File, std::string_view TextValue);
};
} // namespace Mod::SDKTool
