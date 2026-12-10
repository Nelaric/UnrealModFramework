// Copyright (c) 2026 Nelaric Contributors
/** @file GenerationInputReader.h */
#pragma once

#include "Analysis/Declarations/Generation/GenerationInput.h"

#include <filesystem>

namespace Mod::HeaderTool
{
namespace fs = std::filesystem;

class GenerationInputReader
{
public:
	/// Reads and validates a generation request and resolves its paths.
	static GenerationInput LoadGenerationInput(const fs::path& File);
};
} // namespace Mod::HeaderTool
