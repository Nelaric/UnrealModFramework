// Copyright (c) 2026 Nelaric Contributors
/** @file SourceToolInvocation.h
 * @brief Builds the requests used for Hook source analysis.
 * @details Part of ModTool's declaration analysis.
 */
#pragma once

#include "Contracts/HookSource.h"
#include "Analysis/Declarations/Generation/GenerationModel.h"

#include "Analysis/Declarations/Generation/ModuleInput.h"

#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace Mod::HeaderTool
{
namespace fs = std::filesystem;

/// Input and destination identities for rewriting the target's Hooks.
struct HookSourceWork
{
	/// Records the request selected for the hook source work.
	Tools::HookSourceRequest Request;
	/// Collection of modules tracked by the hook source work.
	std::vector<ModuleInput> Modules;
	/// Filesystem location for external tool used by the hook source work.
	fs::path ExternalTool;
	/// Filesystem location for scratch used by the hook source work.
	fs::path ScratchDirectory;
	/// Flag consulted when handling validate only in the hook source work.
	bool bValidateOnly;
	/// Whether the header definitions operation is permitted.
	bool bAllowHeaderDefinitions;
};

/// Original source identities and generated Hook replacement files.
struct HookSourceArtifacts
{
	/// Filesystem location for tool used by the hook source artifacts.
	fs::path Tool;
	/// Lookup table for files maintained by the hook source artifacts.
	std::map<std::string, std::string> Files;
};

/// Builds the requests used for Hook source analysis.
class SourceToolInvocation
{
public:
	/** @brief Plans source rewriting only when the target needs Hook artifacts.
	 * @param Model Model supplied for the current operation.
	 * @param Database Database supplied for the current operation.
	 * @param ClangLibrary Clang library supplied for the current operation.
	 * @param SourceTool Source tool supplied for the current operation.
	 * @return The prepare, if available.
	 */
	static std::optional<HookSourceWork> Prepare(const GenerationModel& Model, const fs::path& Database,
	                                             const fs::path& ClangLibrary, const fs::path& SourceTool);
	/** @brief Converts source-tool results to files for MHT's publication batch.
	 * @param Work Work supplied for the current operation.
	 * @return Hook source artifacts result for rewrite.
	 */
	static HookSourceArtifacts Rewrite(const HookSourceWork& Work);

private:
	/** @brief Handles source request for the source tool invocation.
	 * @param Model Model supplied for the current operation.
	 * @param Database Database supplied for the current operation.
	 * @param ClangLibrary Clang library supplied for the current operation.
	 * @return Hook source request result for source request.
	 */
	static Tools::HookSourceRequest SourceRequest(const GenerationModel& Model, const fs::path& Database,
	                                              const fs::path& ClangLibrary);
};
} // namespace Mod::HeaderTool
