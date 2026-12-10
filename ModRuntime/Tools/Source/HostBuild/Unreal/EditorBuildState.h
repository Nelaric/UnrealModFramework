// Copyright (c) 2026 Nelaric Contributors
/** @file EditorBuildState.h
 * @brief Records the Editor build state used by host workflows.
 * @details Part of ModTool's host build tools.
 */
#pragma once

#include <filesystem>
#include <nlohmann/json.hpp>

namespace Mod::BuildTool
{
struct UEHookTarget;

/// Evidence produced around a successful UBT Editor build.
class EditorBuildState
{
public:
	/** @brief Captures the build inputs at the start of UBT's Editor pre-build
	 * steps.
	 * @param Target Target supplied for the current operation.
	 */
	static void Capture(const UEHookTarget& Target);
	/** @brief Records a completed Editor build for later reuse.
	 * @details Includes the receipt, manifests, images and UHT outputs.
	 * @param Target Target supplied for the current operation.
	 */
	static void Record(const UEHookTarget& Target);
	/** @brief Checks whether UBT has recorded build evidence for this variant.
	 * @param Target Target supplied for the current operation.
	 * @return True when the evidence condition holds.
	 */
	static bool HasEvidence(const UEHookTarget& Target);
	/** @brief Returns the verified on-disk build or reports why it cannot be used.
	 * @param Target Target supplied for the current operation.
	 * @return JSON result for validate.
	 */
	static nlohmann::json Validate(const UEHookTarget& Target);
	/** @brief Snapshots generated reflection files before a contract-only UHT
	 * pass.
	 * @param Target Target supplied for the current operation.
	 * @return JSON result for UHT outputs.
	 */
	static nlohmann::json UHTOutputs(const UEHookTarget& Target);
	/** @brief Returns the current installation identity used for local Editor
	 * tasks.
	 * @param Engine Unreal Engine installation used by the selected build.
	 * @return JSON result for engine identity.
	 */
	static nlohmann::json EngineIdentity(const std::filesystem::path& Engine);
};
} // namespace Mod::BuildTool
