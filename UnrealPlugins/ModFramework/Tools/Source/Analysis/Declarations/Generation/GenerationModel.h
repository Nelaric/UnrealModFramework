// Copyright (c) 2026 Nelaric Contributors
/** @file GenerationModel.h
 * @brief Groups resolved exports and identities before rendering.
 * @details Part of ModTool's declaration analysis.
 */
#pragma once

#include "Analysis/Declarations/Generation/APIExport.h"
#include "Analysis/Declarations/Generation/Extension.h"
#include "Analysis/Declarations/Generation/GenerationInput.h"
#include "Analysis/Declarations/Generation/ResolvedType.h"
#include "Analysis/Declarations/Generation/TypeIdentity.h"

#include <filesystem>
#include <map>
#include <nlohmann/json.hpp>
#include <set>
#include <string>
#include <vector>

namespace Mod::HeaderTool
{
namespace fs = std::filesystem;

/// Accumulates analyzed exports and dependencies for artifact generation.
struct GenerationModel
{
	/// Stores the generation input used by the generation model.
	GenerationInput Input;
	/// Flag consulted when handling SDK contract in the generation model.
	bool bSDKContract = false;
	/// Filesystem location for lifecycle source used by the generation model.
	fs::path LifecycleSource;
	/** @brief Active target's trusted authoring registrations, excluded from
	 * the public game API.
	 */
	nlohmann::json Authoring = nlohmann::json::object();
	/// Editor catalogs or null for generation without host metadata.
	nlohmann::json HostContentContract;
	/// Collection of ap is tracked by the generation model.
	std::vector<APIExport> APIs;
	/// Lookup table for extensions maintained by the generation model.
	std::map<std::string, Extension> Extensions;
	/// Lookup table for hook sources maintained by the generation model.
	std::map<std::string, std::string> HookSources;
	/// Lookup table for native method units maintained by the generation model.
	std::map<std::string, std::set<fs::path>> NativeMethodUnits;
	/// Lookup table for header method units maintained by the generation model.
	std::map<std::string, std::set<fs::path>> HeaderMethodUnits;
	/// Lookup table for types maintained by the generation model.
	std::map<std::string, ResolvedType> Types;
	/// Lookup table for identity owners maintained by the generation model.
	std::map<std::string, std::pair<std::string, TypeIdentity>> IdentityOwners;
	/// Collection of dependencies tracked by the generation model.
	std::set<fs::path> Dependencies;
	/// Collection of commands tracked by the generation model.
	std::vector<std::string> Commands;
	/// Records the clang version selected for the generation model.
	std::string ClangVersion;
	/// Collection of config roots tracked by the generation model.
	std::vector<fs::path> ConfigRoots;
	/// Lookup table for context macros maintained by the generation model.
	std::map<std::string, std::map<std::string, std::string>> ContextMacros;

	/** @brief Reports whether the generation model allows header hook definitions.
	 * @return True when the header hook definitions condition holds.
	 */
	bool AllowsHeaderHookDefinitions() const
	{
		return Input.bStockSourceCopies || bSDKContract;
	}
};
} // namespace Mod::HeaderTool
