// Copyright (c) 2026 Nelaric Contributors
/** @file MetadataBundle.h */
#pragma once

#include <filesystem>
#include <nlohmann/json.hpp>

namespace Mod::BuildTool
{
struct UEHookTarget;

class MetadataBundle
{
public:
	enum class EPhase
	{
		Both,
		Bootstrap,
		Export,
		ExistingEditor,
	};

	/// Prepares the Editor, exports metadata, or performs both phases.
	static void Prepare(const UEHookTarget& Producer, EPhase Phase);
	/// Records the saved source and discovery inputs before interactive extraction.
	static nlohmann::json EditorInputs(const UEHookTarget& Producer, const std::filesystem::path& ScopeFile);
	/// Seals validated snapshots exported by the running Editor into a local bundle.
	static void ImportEditorExports(const UEHookTarget& Producer, const std::filesystem::path& Directory,
	                                const nlohmann::json& Types, const nlohmann::json& Before);
	/// Checks a bundle against the specified project, engine and target.
	static void Validate(const UEHookTarget& Target);
	/// Validates a portable bundle and writes target-local inputs for UHT.
	static void Consume(const UEHookTarget& Target, const std::filesystem::path& Destination);
	/// Imports metadata produced by the Editor on behalf of the current native build.
	static nlohmann::json ProcessNativeBuild(const nlohmann::json& Request);
	/// Queries the available target types through UBT.
	static nlohmann::json QueryTargets(const UEHookTarget& Target, const std::filesystem::path& Output,
	                                   bool bIncludeNonDefault);
};
} // namespace Mod::BuildTool
