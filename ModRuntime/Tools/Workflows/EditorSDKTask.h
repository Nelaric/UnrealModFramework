// Copyright (c) 2026 Nelaric Contributors
/** @file EditorSDKTask.h */
#pragma once

#include <filesystem>
#include <nlohmann/json.hpp>

namespace Mod::BuildTool
{
/// Owns one interactive SDK build across the lifetime of the host Editor.
class EditorSDKTask
{
public:
	/// Coordinates host validation, optional restart and SDK publication.
	static void Run(const std::filesystem::path& TaskFile);
	/// Exports metadata and generates SDK inputs against an already built project.
	static nlohmann::json PrepareAuthorContracts(const std::filesystem::path& Project,
	                                             const std::filesystem::path& Engine);
	/// Revalidates the saved inputs immediately before MDT publishes its result.
	static void ValidatePublishInputs(const std::filesystem::path& TaskFile);
};
} // namespace Mod::BuildTool
