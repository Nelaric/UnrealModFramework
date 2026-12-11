// Copyright (c) 2026 Nelaric Contributors
/** @file OwnedStage.h
 * @brief Manages the temporary output directory for a host build.
 * @details Part of ModTool's host build tools.
 */
#pragma once

#include <filesystem>

namespace Mod::BuildTool
{
namespace fs = std::filesystem;

/// Removes a temporary stage within its owned parent on scope exit.
struct OwnedStage
{
	/// Filesystem location for path used by the owned stage.
	fs::path Path;
	/// Filesystem location for parent used by the owned stage.
	fs::path Parent;
	/// Releases resources owned by the owned stage.
	~OwnedStage();
};
} // namespace Mod::BuildTool
