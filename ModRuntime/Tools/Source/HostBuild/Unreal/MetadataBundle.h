// Copyright (c) 2026 Nelaric Contributors
/** @file MetadataBundle.h */
#pragma once

#include <filesystem>
#include <nlohmann/json.hpp>

namespace Mod::BuildTool
{
struct UEHookTarget;

/// Produces and consumes the versioned metadata used by UHT and MHT.
class MetadataBundle
{
public:
	/// Selects the Editor preparation and export work for this invocation.
	enum class EPhase
	{
		/// Prepares the Editor when needed and exports metadata.
		Both,
		/// Prepares the Editor and records its build identity.
		Bootstrap,
		/// Exports from a previously built Editor and checks bootstrap evidence.
		Export,
		/// Exports metadata using the existing project Editor build receipt.
		ExistingEditor,
	};

	/// Prepares the Editor, exports metadata, or performs both phases.
	static void Prepare(const UEHookTarget& Producer, EPhase Phase);
	/// Captures the source and discovery inputs before interactive export.
	static nlohmann::json EditorInputs(const UEHookTarget& Producer);
	/// Writes a local metadata bundle from validated Editor snapshots.
	static void ImportEditorExports(const UEHookTarget& Producer, const std::filesystem::path& Directory,
	                                const nlohmann::json& Types, const nlohmann::json& Before);
	/// Checks a bundle against the specified project, engine and target.
	static void Validate(const UEHookTarget& Target);
	/// Validates a portable bundle and writes target-local inputs for UHT.
	static void Consume(const UEHookTarget& Target, const std::filesystem::path& Destination);
	/// Imports Editor metadata for the current native build.
	static nlohmann::json ProcessNativeBuild(const nlohmann::json& Request);
	/// Queries the available target types through UBT.
	static nlohmann::json QueryTargets(const UEHookTarget& Target, const std::filesystem::path& Output,
	                                   bool bIncludeNonDefault);
};
} // namespace Mod::BuildTool
