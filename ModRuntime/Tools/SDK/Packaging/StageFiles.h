// Copyright (c) 2026 Nelaric Contributors
/** @file StageFiles.h */
#pragma once

#include <filesystem>
#include <string_view>

namespace Mod::SDKTool
{
namespace fs = std::filesystem;

class StageFiles
{
public:
	static void CopyFile(const fs::path& Source, const fs::path& Destination);
	static void CopyTree(const fs::path& Source, const fs::path& Destination, std::string_view ExcludedExtension = {});
	/** @brief Replaces a published directory with its staged copy.
	 * @see Mod::Platform::ReplaceDirectory for locks and backup ownership.
	 */
	static void ReplaceDirectory(const fs::path& Incoming, const fs::path& Destination);
};
} // namespace Mod::SDKTool
