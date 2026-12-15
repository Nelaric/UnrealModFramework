// Copyright (c) 2026 Nelaric Contributors
/** @file UEHookActions.h
 * @brief Finds build actions used by generated Hook sources.
 * @details Part of ModTool's host build tools.
 */
#pragma once

#include <filesystem>
#include <map>
#include <nlohmann/json.hpp>
#include <string>

namespace Mod::BuildTool
{
namespace fs = std::filesystem;

/// Identifies a source file and its generated Hook compile replacement.
struct UEHookSource
{
	/// Filesystem location for copy used by the Unreal hook source.
	fs::path Copy;
	/// Digest of the generated input.
	std::string GeneratedHash;
	/** @brief Compares the associated Unreal hook source values.
	 * @return Whether the Unreal hook source accepted the requested operation.
	 */
	bool operator==(const UEHookSource&) const = default;
};

/// Type used for Unreal hook sources in the Unreal host build.
using UEHookSources = std::map<fs::path, UEHookSource>;
/// Type used for Unreal hook objects in the Unreal host build.
using UEHookObjects = std::map<fs::path, fs::path>;

/// Resolves Hook compile substitutions against exported UBT actions.
class UEHookActions
{
public:
	/** @brief Restores exported dependencies and substitutes generated compile
	 * inputs.
	 * @param Graph Graph supplied for the current operation.
	 * @param Sources Sources supplied for the current operation.
	 * @param Stage Dispatch stage at which the callback or action applies.
	 * @return Unreal hook objects result for prepare.
	 */
	static UEHookObjects Prepare(nlohmann::json& Graph, const UEHookSources& Sources, const fs::path& Stage);
	/** @brief Substitutes inputs in compile actions whose dependencies UBT already
	 * owns.
	 * @param Actions Actions supplied for the current operation.
	 * @param Sources Sources supplied for the current operation.
	 * @param ResponseDirectory Response directory supplied for the current
	 * operation.
	 * @return Unreal hook objects result for replace compile sources.
	 */
	static UEHookObjects ReplaceCompileSources(nlohmann::json& Actions, const UEHookSources& Sources,
	                                           const fs::path& ResponseDirectory);
};
} // namespace Mod::BuildTool
