// Copyright (c) 2026 Nelaric Contributors
/** @file GenerationInputReader.h
 * @brief Decodes and validates the UHT build-input document.
 * @details Part of ModTool's declaration analysis.
 */
#pragma once

#include "Analysis/Declarations/Generation/GenerationInput.h"

#include <filesystem>

namespace Mod::HeaderTool
{
namespace fs = std::filesystem;

/// Decodes and validates the UHT build-input document.
class GenerationInputReader
{
public:
	/** @brief Reads and validates a generation request and resolves its paths.
	 * @param File Filesystem path supplied as file for the generation input
	 * reader.
	 * @return Generation input result for load generation input.
	 */
	static GenerationInput LoadGenerationInput(const fs::path& File);
};
} // namespace Mod::HeaderTool
