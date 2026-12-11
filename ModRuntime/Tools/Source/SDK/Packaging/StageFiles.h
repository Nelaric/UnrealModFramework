// Copyright (c) 2026 Nelaric Contributors
/** @file StageFiles.h
 * @brief Stages validated inputs into the SDK output layout.
 * @details Part of ModTool's SDK generation and packaging.
 */
#pragma once

#include <filesystem>
#include <string_view>

namespace Mod::SDKTool
{
namespace fs = std::filesystem;

/// Stages validated inputs into the SDK output layout.
class StageFiles
{
public:
	/** @brief Copies one file into staging and fails if the destination exists.
	 * @param Source Filesystem path supplied as source for the stage files.
	 * @param Destination Destination supplied for the current operation.
	 */
	static void CopyFile(const fs::path& Source, const fs::path& Destination);
	/**
	 * @brief Copies package files into staging and rejects symbolic links.
	 * @param ExcludedExtension Exact extension, including its dot, to skip. An
	 * empty string copies every regular file.
	 * @param Source Filesystem path supplied as source for the stage files.
	 * @param Destination Destination supplied for the current operation.
	 */
	static void CopyTree(const fs::path& Source, const fs::path& Destination, std::string_view ExcludedExtension = {});
	/** @brief Replaces a published directory with its staged copy.
	 * @see Mod::Platform::ReplaceDirectory for locks and backup ownership.
	 * @param Incoming Incoming supplied for the current operation.
	 * @param Destination Destination supplied for the current operation.
	 */
	static void ReplaceDirectory(const fs::path& Incoming, const fs::path& Destination);
};
} // namespace Mod::SDKTool
