// Copyright (c) 2026 Nelaric Contributors
/** @file GenerationInput.h
 * @brief Carries the validated build inputs for declaration generation.
 * @details Part of ModTool's declaration analysis.
 */
#pragma once

#include "Analysis/Declarations/Generation/ModuleInput.h"
#include "Analysis/Declarations/Project/Project.h"

#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace Mod::HeaderTool
{
namespace fs = std::filesystem;

/// Connects a C++ declaration to the reflected UE type identity.
struct ReflectedType
{
	/// Module whose inputs or declarations are being processed.
	std::string Module;
	/// Filesystem location for path used by the reflected type.
	std::string Path;
	/// Identifier used by the reflected type to match the legacy.
	std::string LegacyId;
};

/// The UBT generation request for a specific project target variant.
struct GenerationInput
{
	/// Unreal project used as the input scope for the operation.
	Mod::HeaderTool::Project Project;
	/// Filesystem location for file used by the generation input.
	fs::path File;
	/// Filesystem location for database used by the generation input.
	fs::path Database;
	/// Records the project name selected for the generation input.
	std::string ProjectName;
	/// Records the native namespace selected for the generation input.
	std::string NativeNamespace;
	/// Records the target selected for the generation input.
	std::string Target;
	/// Target platform used to select compatible artifacts.
	std::string Platform;
	/// Unreal build configuration used to select artifacts.
	std::string Configuration;
	/// CPU architecture that the selected build targets.
	std::string Architecture;
	/// Flag consulted when handling stock source copies in the generation input.
	bool bStockSourceCopies = false;
	/// Collection of modules tracked by the generation input.
	std::vector<ModuleInput> Modules;
	/// Records the blueprint binding module selected for the generation input.
	std::optional<ModuleInput> BlueprintBindingModule;
	/// Lookup table for reflection maintained by the generation input.
	std::map<std::pair<std::string, fs::path>, ReflectedType> Reflection;
	/// Collection of analysis arguments tracked by the generation input.
	std::vector<std::string> AnalysisArguments;
	/// Lookup table for path roots maintained by the generation input.
	std::map<std::string, fs::path> PathRoots;
};
} // namespace Mod::HeaderTool
