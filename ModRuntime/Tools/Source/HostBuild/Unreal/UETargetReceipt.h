// Copyright (c) 2026 Nelaric Contributors
/** @file UETargetReceipt.h
 * @brief Reads Unreal target receipts for artifact verification.
 * @details Part of ModTool's host build tools.
 */
#pragma once

#include <filesystem>
#include <string_view>

namespace Mod::BuildTool
{
namespace fs = std::filesystem;

/// Loads Unreal target receipts for artifact verification.
class UETargetReceipt
{
public:
	/** @brief Resolves a product path relative to the UE project when needed.
	 * @param ProjectRoot Location used for the project.
	 * @param Path Location used for the path.
	 * @return Path to the Unreal product path.
	 */
	static fs::path UEProductPath(const fs::path& ProjectRoot, std::string_view Path);
};
} // namespace Mod::BuildTool
