// Copyright (c) 2026 Nelaric Contributors
/** @file EditorSdkTask.h */
#pragma once

#include <filesystem>

namespace Mod::BuildTool
{
/// Owns one interactive SDK build across the lifetime of the host Editor.
class EditorSdkTask
{
public:
	/// Coordinates host validation, optional restart and SDK publication.
	static void Run(const std::filesystem::path& TaskFile);
	/// Revalidates the saved inputs immediately before MDT publishes its result.
	static void ValidatePublishInputs(const std::filesystem::path& TaskFile);
};
} // namespace Mod::BuildTool
