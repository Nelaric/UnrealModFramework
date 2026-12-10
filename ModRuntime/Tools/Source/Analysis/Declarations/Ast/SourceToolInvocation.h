// Copyright (c) 2026 Nelaric Contributors
/** @file SourceToolInvocation.h */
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
	Tools::HookSourceRequest Request;
	std::vector<ModuleInput> Modules;
	fs::path ExternalTool;
	fs::path ScratchDirectory;
	bool bValidateOnly;
	bool bAllowHeaderDefinitions;
};

/// Original source identities and generated Hook replacement files.
struct HookSourceArtifacts
{
	fs::path Tool;
	std::map<std::string, std::string> Files;
};

class SourceToolInvocation
{
public:
	/// Plans source rewriting only when the target needs Hook artifacts.
	static std::optional<HookSourceWork> Prepare(const GenerationModel& Model, const fs::path& Database,
	                                             const fs::path& ClangLibrary, const fs::path& SourceTool);
	/// Converts source-tool results to files for MHT's publication batch.
	static HookSourceArtifacts Rewrite(const HookSourceWork& Work);

private:
	static Tools::HookSourceRequest SourceRequest(const GenerationModel& Model, const fs::path& Database,
	                                              const fs::path& ClangLibrary);
};
} // namespace Mod::HeaderTool
