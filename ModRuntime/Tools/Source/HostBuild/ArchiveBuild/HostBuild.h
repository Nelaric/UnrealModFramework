// Copyright (c) 2026 Nelaric Contributors
/** @file HostBuild.h
 * @brief Coordinates compilation and publication of a host archive.
 * @details Part of ModTool's host build tools.
 */
#pragma once

#include <filesystem>
#include <nlohmann/json.hpp>
#include <string_view>

namespace Mod::BuildTool
{
namespace fs = std::filesystem;
using Json = nlohmann::json;

/// Manages the archive for one producer context and generation batch.
class HostBuild
{
public:
	/** @brief Associates the producer context with its generated artifacts.
	 * @param ContextFile Location used for the context.
	 * @param ManifestFile Location used for the manifest.
	 */
	HostBuild(fs::path ContextFile, fs::path ManifestFile);

	/** @brief Reports the archive's input fingerprint and whether it can be
	 * reused.
	 * @return JSON result for plan.
	 */
	Json Plan() const;
	/** @brief Builds or reuses the archive for one generation.
	 * @param ExpectedInput Fingerprint returned by Plan, or empty for the
	 * current inputs. A mismatch requires planning again.
	 * @return A plan with status Built or UpToDate.
	 * @details Holds the generation and archive locks. Rechecks inputs and
	 * records compiler-discovered dependencies before publishing.
	 */
	Json Build(std::string_view ExpectedInput) const;
	/** @brief Verifies that a successful link used the current archive.
	 * @pre LinkReceipt comes from the trusted producer of the owning image.
	 * @return A UMF.ModHostLinkedArtifacts record with verified identities.
	 * @details Requires agreement on target, owning image, generation,
	 * archive receipt and retention of the registration anchor.
	 * @param LinkReceipt Link receipt supplied for the current operation.
	 */
	Json Finalize(const fs::path& LinkReceipt) const;

private:
	/// Filesystem location for context used by the host build.
	fs::path Context;
	/// Filesystem location for manifest used by the host build.
	fs::path Manifest;
};
} // namespace Mod::BuildTool
