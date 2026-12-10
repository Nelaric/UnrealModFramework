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
	/// Snapshots source inputs and the on-disk asset inventory before export.
	static nlohmann::json EditorInputs(const UEHookTarget& Producer);
	/** @brief Writes a local bundle from snapshots exported by the Editor.
	 * @pre Producer is configured for local metadata.
	 * @param Directory Contains MetadataOptions.json and BlueprintExports.json.
	 * @param Before Pre-export inventory returned by EditorInputs.
	 * @throws std::runtime_error if inputs changed during extraction.
	 */
	static void ImportEditorExports(const UEHookTarget& Producer, const std::filesystem::path& Directory,
	                                const nlohmann::json& Types, const nlohmann::json& Before);
	/// Checks a bundle against the specified project, engine and target.
	static void Validate(const UEHookTarget& Target);
	/// Validates a portable bundle and writes target-local inputs for UHT.
	static void Consume(const UEHookTarget& Target, const std::filesystem::path& Destination);
	/** @brief Handles a native build's UMF.NativeBuildMetadata request.
	 * @details capture returns the pre-export inventory. reuse attempts to
	 * materialize target-local inputs and reports ready=false if reuse fails.
	 * import publishes the Editor export and materializes the inputs.
	 */
	static nlohmann::json ProcessNativeBuild(const nlohmann::json& Request);
	/// Queries the available target types through UBT.
	static nlohmann::json QueryTargets(const UEHookTarget& Target, const std::filesystem::path& Output,
	                                   bool bIncludeNonDefault);
};
} // namespace Mod::BuildTool
