// Copyright (c) 2026 Nelaric Contributors
/** @file EditorBuildState.h */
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
	/// Captures the build inputs at the start of UBT's Editor pre-build steps.
	static void Capture(const UEHookTarget& Target);
	/** @brief Records a completed Editor build for later reuse.
	 * @details Includes the receipt, manifests, images and UHT outputs.
	 */
	static void Record(const UEHookTarget& Target);
	/// Checks whether UBT has recorded build evidence for this variant.
	static bool HasEvidence(const UEHookTarget& Target);
	/// Returns the verified on-disk build or reports why it cannot be used.
	static nlohmann::json Validate(const UEHookTarget& Target);
	/// Snapshots generated reflection files before a contract-only UHT pass.
	static nlohmann::json UHTOutputs(const UEHookTarget& Target);
	/// Returns the current installation identity used for local Editor tasks.
	static nlohmann::json EngineIdentity(const std::filesystem::path& Engine);
};
} // namespace Mod::BuildTool
