// Copyright (c) 2026 Nelaric Contributors
/** @file UEHookBuild.h
 * @brief Coordinates the Unreal build of Hook-enabled modules.
 * @details Part of ModTool's host build tools.
 */
#pragma once

#include <filesystem>
#include <nlohmann/json.hpp>
#include <string>

namespace Mod::BuildTool
{
namespace fs = std::filesystem;

/// Identifies the project, target variant and applicable metadata inputs.
struct UEHookTarget
{
	/// Unreal Engine installation used by the selected build.
	fs::path Engine;
	/// Unreal project used as the input scope for the operation.
	fs::path Project;
	/// Records the target selected for the Unreal hook target.
	std::string Target;
	/// Target platform used to select compatible artifacts.
	std::string Platform;
	/// Unreal build configuration used to select artifacts.
	std::string Configuration;
	/// CPU architecture that the selected build targets.
	std::string Architecture;
	/// Records the mode selected for the Unreal hook target.
	std::string Mode;
	/// Filesystem location for metadata used by the Unreal hook target.
	fs::path Metadata;
	/// Records the source commit selected for the Unreal hook target.
	std::string SourceCommit;
	/// Records the engine commit selected for the Unreal hook target.
	std::string EngineCommit;
	/// Flag consulted when handling local metadata in the Unreal hook target.
	bool bLocalMetadata = false;
};

/// Owns UBT operations for targets that use ModRuntime exports.
class UEHookBuild
{
public:
	/** @brief Builds one UBT target using the current MHT-generated Hook sources.
	 * @param Target Target supplied for the current operation.
	 */
	static void Run(const UEHookTarget& Target);
	/** @brief Reports whether the target's UBT graph includes ModRuntime.
	 * @param Target Target supplied for the current operation.
	 * @return Whether the Unreal hook build accepted the requested operation.
	 */
	static bool UsesModRuntime(const UEHookTarget& Target);
	/** @brief Builds a target without the ModRuntime host pipeline.
	 * @param Target Target supplied for the current operation.
	 */
	static void BuildWithoutExports(const UEHookTarget& Target);
	/** @brief Updates one Editor's native reflection in place after the Editor
	 * exits.
	 * @param Target Target supplied for the current operation.
	 */
	static void RefreshEditor(const UEHookTarget& Target);
	/** @brief Runs UHT and MHT without compiling or linking the host target.
	 * @param Target Target supplied for the current operation.
	 * @param Root Filesystem directory supplied as root for the Unreal hook
	 * build.
	 */
	static void GenerateContract(const UEHookTarget& Target, const fs::path& Root);
	/** @brief Returns the target-local directory of inputs consumed by generation.
	 * @param Target Target supplied for the current operation.
	 * @return Path to the metadata inputs.
	 */
	static fs::path MetadataInputs(const UEHookTarget& Target);
	/** @brief Supplies replacement compile inputs to an already running UBT build.
	 * @param Actions Actions supplied for the current operation.
	 */
	static void RewriteNativeCompileActions(const fs::path& Actions);
	/** @brief Exports the outdated action graph for a monolithic Game.
	 * @param bPrepare Selects the checkpoint preparation graph. The resume
	 * graph requires imported metadata and uses generated Hook inputs.
	 * @param Actions Destination for the graph and its target evidence.
	 * @param Target Target supplied for the current operation.
	 */
	static void ExportGameActions(const UEHookTarget& Target, const fs::path& Actions, bool bPrepare);
	/** @brief Executes the supplied UBT actions for a monolithic Game.
	 * @pre Actions belongs to this target's project and variant.
	 * @details An empty graph needs no execution.
	 * @param Target Target supplied for the current operation.
	 * @param Actions Actions supplied for the current operation.
	 */
	static void ExecuteGameActions(const UEHookTarget& Target, const fs::path& Actions);
	/** @brief Verifies which compiled image supplies a Runtime module in the
	 * receipt.
	 * @param Target Target supplied for the current operation.
	 * @param Module Module whose inputs or declarations are being processed.
	 * @return JSON result for verify game runtime.
	 */
	static nlohmann::json VerifyGameRuntime(const UEHookTarget& Target, const std::string& Module);
};
} // namespace Mod::BuildTool
