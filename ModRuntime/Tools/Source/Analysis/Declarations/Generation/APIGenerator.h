// Copyright (c) 2026 Nelaric Contributors
/** @file APIGenerator.h
 * @brief Builds resolved API entries from the selected exports.
 * @details Part of ModTool's declaration analysis.
 */
#pragma once

#include "Analysis/Declarations/Generation/GenerationInput.h"

#include <filesystem>
#include <nlohmann/json.hpp>

namespace Mod::HeaderTool
{
namespace fs = std::filesystem;
using Json = nlohmann::json;

/// Turns a UBT generation request into verified export artifacts.
class APIGenerator
{
public:
	/** @brief Initializes an API generator for declaration generation.
	 * @param BuildInput Build input supplied for the current operation.
	 */
	explicit APIGenerator(const fs::path& BuildInput);
	/** @brief Analyzes the target, renders its artifacts and publishes the
	 * manifest.
	 * @param OutputDirectory Destination for the output directory.
	 * @param Options Options controlling the current operation.
	 * @param ClangLibrary Clang library supplied for the current operation.
	 * @param LifecycleSource Lifecycle source supplied for the current operation.
	 * @param BlueprintSnapshot Blueprint snapshot supplied for the current
	 * operation.
	 * @param ConfiguredSourceTool Configured source tool supplied for the current
	 * operation.
	 * @param bSDKContract Whether to apply the SDK contract behavior.
	 */
	void Generate(const fs::path& OutputDirectory, const fs::path& Options, const fs::path& ClangLibrary,
	              const fs::path& LifecycleSource, const fs::path& BlueprintSnapshot,
	              const fs::path& ConfiguredSourceTool, bool bSDKContract) &&;

private:
	/// Stores the generation input used by the API generator.
	GenerationInput Input;
};
} // namespace Mod::HeaderTool
