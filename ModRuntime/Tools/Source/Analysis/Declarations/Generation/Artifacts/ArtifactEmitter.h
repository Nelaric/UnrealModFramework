// Copyright (c) 2026 Nelaric Contributors
/** @file ArtifactEmitter.h */
#pragma once

#include "Analysis/Declarations/Generation/GenerationModel.h"

#include <filesystem>

namespace Mod::HeaderTool
{
namespace fs = std::filesystem;

class ArtifactEmitter
{
public:
	/// Publishes a rendered artifact batch and prints its manifest path.
	static void Emit(GenerationModel Model, const fs::path& OutputDirectory);
};
} // namespace Mod::HeaderTool
