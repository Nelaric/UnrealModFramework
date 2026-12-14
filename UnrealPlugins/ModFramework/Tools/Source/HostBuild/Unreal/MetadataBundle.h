// Copyright (c) 2026 Nelaric Contributors
/** @file MetadataBundle.h
 * @brief Validates and transfers Editor metadata for a Game target.
 * @details Part of ModTool's host build tools.
 */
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

	/** @brief Prepares the Editor, exports metadata, or performs both phases.
	 * @param Producer Producer supplied for the current operation.
	 * @param Phase Phase supplied for the current operation.
	 */
	static void Prepare(const UEHookTarget& Producer, EPhase Phase);
	/** @brief Snapshots source inputs and the on-disk asset inventory before
	 * export.
	 * @param Producer Producer supplied for the current operation.
	 * @return JSON result for editor inputs.
	 */
	static nlohmann::json EditorInputs(const UEHookTarget& Producer);
	/** @brief Writes a local bundle from snapshots exported by the Editor.
	 * @pre Producer is configured for local metadata.
	 * @param Directory Contains MetadataOptions.json and BlueprintExports.json.
	 * @param Before Pre-export inventory returned by EditorInputs.
	 * @throws std::runtime_error if inputs changed during extraction.
	 * @param Producer Producer supplied for the current operation.
	 * @param Types Types supplied for the current operation.
	 */
	static void ImportEditorExports(const UEHookTarget& Producer, const std::filesystem::path& Directory,
	                                const nlohmann::json& Types, const nlohmann::json& Before);
	/** @brief Checks a bundle against the specified project, engine and target.
	 * @param Target Target supplied for the current operation.
	 */
	static void Validate(const UEHookTarget& Target);
	/** @brief Validates a portable bundle and writes target-local inputs for UHT.
	 * @param Target Target supplied for the current operation.
	 * @param Destination Destination supplied for the current operation.
	 */
	static void Consume(const UEHookTarget& Target, const std::filesystem::path& Destination);
	/** @brief Handles a native build's UMF.NativeBuildMetadata request.
	 * @details capture returns the pre-export inventory. reuse attempts to
	 * materialize target-local inputs and reports ready=false if reuse fails.
	 * import publishes the Editor export and materializes the inputs.
	 * @param Request Inputs already selected for this operation.
	 * @return JSON result for process native build.
	 */
	static nlohmann::json ProcessNativeBuild(const nlohmann::json& Request);
	/** @brief Queries the available target types through UBT.
	 * @param Target Target supplied for the current operation.
	 * @param Output Destination for the path.
	 * @param bIncludeNonDefault Whether to apply the include non default
	 * behavior.
	 * @return JSON result for query targets.
	 */
	static nlohmann::json QueryTargets(const UEHookTarget& Target, const std::filesystem::path& Output,
	                                   bool bIncludeNonDefault);
};
} // namespace Mod::BuildTool
