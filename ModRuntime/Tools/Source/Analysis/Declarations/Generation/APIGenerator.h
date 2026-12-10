// Copyright (c) 2026 Nelaric Contributors
/** @file APIGenerator.h */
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
	explicit APIGenerator(const fs::path& BuildInput);
	/// Analyzes the target, renders its artifacts and publishes the manifest.
	void Generate(const fs::path& OutputDirectory, const fs::path& Options, const fs::path& ClangLibrary,
	              const fs::path& LifecycleSource, const fs::path& BlueprintSnapshot,
	              const fs::path& ConfiguredSourceTool, bool bSDKContract) &&;

private:
	GenerationInput Input;
};
} // namespace Mod::HeaderTool
