// Copyright (c) 2026 Nelaric Contributors
/** @file GenerationInput.h */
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
	std::string Module;
	std::string Path;
	std::string LegacyId;
};

/// The UBT generation request for a specific project target variant.
struct GenerationInput
{
	Mod::HeaderTool::Project Project;
	fs::path File;
	fs::path Database;
	std::string ProjectName;
	std::string NativeNamespace;
	std::string Target;
	std::string Platform;
	std::string Configuration;
	std::string Architecture;
	bool bStockSourceCopies = false;
	std::vector<ModuleInput> Modules;
	std::optional<ModuleInput> BlueprintBindingModule;
	std::map<std::pair<std::string, fs::path>, ReflectedType> Reflection;
	std::vector<std::string> AnalysisArguments;
	std::map<std::string, fs::path> PathRoots;
};
} // namespace Mod::HeaderTool
