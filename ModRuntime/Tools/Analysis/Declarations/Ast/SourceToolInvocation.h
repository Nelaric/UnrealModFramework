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

struct HookSourceWork
{
	Tools::HookSourceRequest Request;
	std::vector<ModuleInput> Modules;
	fs::path ExternalTool;
	fs::path ScratchDirectory;
	bool bValidateOnly;
	bool bAllowHeaderDefinitions;
};

struct HookSourceArtifacts
{
	fs::path Tool;
	std::map<std::string, std::string> Files;
};

class SourceToolInvocation
{
public:
	static std::optional<HookSourceWork> Prepare(const GenerationModel& Model, const fs::path& Database,
	                                             const fs::path& ClangLibrary, const fs::path& SourceTool);
	static HookSourceArtifacts Rewrite(const HookSourceWork& Work);

private:
	static Tools::HookSourceRequest SourceRequest(const GenerationModel& Model, const fs::path& Database,
	                                              const fs::path& ClangLibrary);
};
} // namespace Mod::HeaderTool
