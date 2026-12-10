// Copyright (c) 2026 Nelaric Contributors
/** @file UEHookActions.h */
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
	fs::path Copy;
	std::string GeneratedHash;
	bool operator==(const UEHookSource&) const = default;
};

using UEHookSources = std::map<fs::path, UEHookSource>;
using UEHookObjects = std::map<fs::path, fs::path>;

/// Resolves Hook compile substitutions against exported UBT actions.
class UEHookActions
{
public:
	/// Restores exported dependencies and substitutes generated compile inputs.
	static UEHookObjects Prepare(nlohmann::json& Graph, const UEHookSources& Sources, const fs::path& Stage);
	/// Substitutes inputs in compile actions whose dependencies UBT already owns.
	static UEHookObjects ReplaceCompileSources(nlohmann::json& Actions, const UEHookSources& Sources,
	                                           const fs::path& ResponseDirectory);
};
} // namespace Mod::BuildTool
