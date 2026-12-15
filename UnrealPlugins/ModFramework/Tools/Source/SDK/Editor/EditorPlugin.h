// Copyright (c) 2026 Nelaric Contributors
/** @file EditorPlugin.h
 * @brief Stages the development plugin into an SDK workspace.
 * @details Part of ModTool's SDK generation and packaging.
 */
#pragma once

#include "SDK/Editor/EditorBuild.h"

#include <filesystem>

namespace Mod::SDKTool
{
namespace fs = std::filesystem;

/// Stages the development plugin into an SDK workspace.
class EditorPlugin
{
public:
	/** @brief Builds and publishes the independent authoring plugin.
	 * @param Editor Editor supplied for the current operation.
	 * @param Package Package supplied for the current operation.
	 */
	static void BuildEditorPlugin(const EditorBuild& Editor, const fs::path& Package);
};
} // namespace Mod::SDKTool
