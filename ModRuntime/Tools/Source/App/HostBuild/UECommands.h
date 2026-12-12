// Copyright (c) 2026 Nelaric Contributors
/** @file UECommands.h
 * @brief Adapts ModTool invocations to Unreal build and metadata operations.
 */
#pragma once

namespace Mod::Tools
{
class ParsedOptions;
}

/// Command entry points for host builds and UBT integration.
namespace Mod::BuildTool
{
struct UEHookTarget;

/// Builds domain inputs from validated CLI options and returns the operation status.
class UECommands
{
public:
	/** @brief Runs the requested Editor bootstrap and metadata export phases.
	 * @param Arguments Validated
	 * preparation parameters.
	 * @return Zero on success. Business errors may throw.
	 */
	static int PrepareMetadata(const Tools::ParsedOptions& Arguments);
	/** @brief Handles a UBT-native metadata request and writes its JSON response.
	 * @param Arguments Validated
	 * request file option.
	 * @return The status of writing the response. Business errors may throw.
	 */
	static int ProcessNativeBuildMetadata(const Tools::ParsedOptions& Arguments);
	/** @brief Validates a metadata bundle against the selected target.
	 * @param Arguments Validated target, bundle
	 * and revision options.
	 * @return Zero on success. Business errors may throw.
	 */
	static int ValidateMetadata(const Tools::ParsedOptions& Arguments);
	/** @brief Imports a verified bundle into the selected target's UHT inputs.
	 * @param Arguments Validated
	 * target, bundle and revision options.
	 * @return Zero on success. Business errors may throw.
	 */
	static int ImportMetadata(const Tools::ParsedOptions& Arguments);
	/** @brief Builds a target with the selected metadata bundle.
	 * @param Arguments Validated build options.
	 *
	 * @return Zero on success. Business errors may throw.
	 */
	static int BuildTarget(const Tools::ParsedOptions& Arguments);
	/** @brief Redirects the supplied compile actions to generated Hook sources.
	 * @param Arguments Validated
	 * compile-action file option.
	 * @return Zero on success. Business errors may throw.
	 */
	static int RewriteNativeCompileActions(const Tools::ParsedOptions& Arguments);
	/** @brief Invalidates metadata watches that no longer match their inputs.
	 * @param Arguments Validated generation
	 * watch path.
	 * @return Zero on success. Business errors may throw.
	 */
	static int RefreshWatches(const Tools::ParsedOptions& Arguments);
	/** @brief Verifies the linked target and reports the generated link receipt.
	 * @param Arguments Validated
	 * generation watch and target receipt paths.
	 * @return The status of writing the JSON report. Business errors
	 * may throw.
	 */
	static int FinalizeTarget(const Tools::ParsedOptions& Arguments);
	/** @brief Resolves the Editor target and writes pre-build or post-build evidence.
	 * @param Arguments Validated
	 * Editor target options.
	 * @param WriteEvidence Operation for the corresponding Editor build stage.
	 *
	 * @return Zero. Evidence failures are diagnostic so unsupported hosts can build.
	 * @throws std::exception if the
	 * engine or project path cannot be resolved.
	 */
	static int WriteEditorBuildEvidence(const Tools::ParsedOptions& Arguments,
	                                    void (*WriteEvidence)(const UEHookTarget&));
	/** @brief Stages host sources for a stock UBT build.
	 * @param Arguments Validated project and target options.

	 * * @return Zero on success. Business errors may throw.
	 */
	static int StageHostSources(const Tools::ParsedOptions& Arguments);
	/** @brief Builds the selected project target.
	 * @param Arguments Validated engine, project and target options.

	 * * @return Zero on success. Business errors may throw.
	 */
	static int BuildProject(const Tools::ParsedOptions& Arguments);
	/** @brief Builds an isolated Development host with the requested SDK plugin, if supplied.
	 * @param Arguments
	 * Validated engine, project and workspace options.
	 * @return The status of writing the JSON report. Business
	 * errors may throw.
	 */
	static int BuildDevelopmentHost(const Tools::ParsedOptions& Arguments);
};
} // namespace Mod::BuildTool
