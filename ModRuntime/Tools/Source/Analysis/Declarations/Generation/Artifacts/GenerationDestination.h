// Copyright (c) 2026 Nelaric Contributors
/** @file GenerationDestination.h */
#pragma once

#include "Analysis/Declarations/Generation/GenerationModel.h"

#include <filesystem>

namespace Mod::HeaderTool
{
namespace fs = std::filesystem;

class GenerationDestination
{
public:
	/// Resolves the output directory and rejects paths containing inputs.
	static fs::path ResolveOutputRoot(const GenerationModel& Model, const fs::path& OutputDirectory);
};
} // namespace Mod::HeaderTool
