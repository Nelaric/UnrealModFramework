// Copyright (c) 2026 Nelaric Contributors
/** @file UEHookBuild.h */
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
	fs::path Engine;
	fs::path Project;
	std::string Target;
	std::string Platform;
	std::string Configuration;
	std::string Architecture;
	std::string Mode;
	fs::path Metadata;
	std::string SourceCommit;
	std::string EngineCommit;
	bool bLocalMetadata = false;
};

/// Owns UBT operations for targets that use ModRuntime exports.
class UEHookBuild
{
public:
	/// Builds one UBT target using the current MHT-generated Hook sources.
	static void Run(const UEHookTarget& Target);
	/// Reports whether the target's UBT graph includes ModRuntime.
	static bool UsesModRuntime(const UEHookTarget& Target);
	/// Builds a target without the ModRuntime host pipeline.
	static void BuildWithoutExports(const UEHookTarget& Target);
	/// Updates one Editor's native reflection in place after the Editor exits.
	static void RefreshEditor(const UEHookTarget& Target);
	/// Runs UHT and MHT without compiling or linking the host target.
	static void GenerateContract(const UEHookTarget& Target, const fs::path& Root);
	/// Returns the target-local directory of inputs consumed by generation.
	static fs::path MetadataInputs(const UEHookTarget& Target);
	/// Supplies replacement compile inputs to an already running UBT build.
	static void RewriteNativeCompileActions(const fs::path& Actions);
	/** @brief Exports the outdated action graph for a monolithic Game.
	 * @param bPrepare Selects the checkpoint preparation graph. The resume
	 * graph requires imported metadata and uses generated Hook inputs.
	 * @param Actions Destination for the graph and its target evidence.
	 */
	static void ExportGameActions(const UEHookTarget& Target, const fs::path& Actions, bool bPrepare);
	/** @brief Executes the supplied UBT actions for a monolithic Game.
	 * @pre Actions belongs to this target's project and variant.
	 * @details An empty graph needs no execution.
	 */
	static void ExecuteGameActions(const UEHookTarget& Target, const fs::path& Actions);
	/// Verifies which compiled image supplies a Runtime module in the receipt.
	static nlohmann::json VerifyGameRuntime(const UEHookTarget& Target, const std::string& Module);
};
} // namespace Mod::BuildTool
