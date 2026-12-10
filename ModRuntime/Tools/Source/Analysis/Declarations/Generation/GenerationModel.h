// Copyright (c) 2026 Nelaric Contributors
/** @file GenerationModel.h */
#pragma once

#include "Analysis/Declarations/Generation/API.h"
#include "Analysis/Declarations/Generation/Extension.h"
#include "Analysis/Declarations/Generation/GenerationInput.h"
#include "Analysis/Declarations/Generation/ResolvedType.h"
#include "Analysis/Declarations/Generation/TypeIdentity.h"

#include <filesystem>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace Mod::HeaderTool
{
namespace fs = std::filesystem;

/// Accumulates analyzed exports and dependencies for artifact generation.
struct GenerationModel
{
	GenerationInput Input;
	bool bSDKContract = false;
	fs::path LifecycleSource;
	std::vector<API> APIs;
	std::map<std::string, Extension> Extensions;
	std::map<std::string, std::string> HookSources;
	std::map<std::string, std::set<fs::path>> NativeMethodUnits;
	std::map<std::string, std::set<fs::path>> HeaderMethodUnits;
	std::map<std::string, ResolvedType> Types;
	std::map<std::string, std::pair<std::string, TypeIdentity>> IdentityOwners;
	std::set<fs::path> Dependencies;
	std::vector<std::string> Commands;
	std::string ClangVersion;
	std::vector<fs::path> ConfigRoots;
	std::map<std::string, std::map<std::string, std::string>> ContextMacros;

	bool AllowsHeaderHookDefinitions() const
	{
		return Input.bStockSourceCopies || bSDKContract;
	}
};
} // namespace Mod::HeaderTool
