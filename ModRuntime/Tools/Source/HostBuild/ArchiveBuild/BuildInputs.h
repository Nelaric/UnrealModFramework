// Copyright (c) 2026 Nelaric Contributors
/** @file BuildInputs.h */
#pragma once

#include "HostBuild/ArchiveBuild/Request.h"

#include <filesystem>
#include <map>
#include <nlohmann/json.hpp>
#include <string>

namespace Mod::BuildTool
{
namespace fs = std::filesystem;
using Json = nlohmann::json;

/// Resolves and fingerprints the inputs a native archive depends on.
class BuildInputs
{
public:
	/// Adds the current digest of a required file to the request.
	static void AddInput(Request& Request, const fs::path& Path);
	/// Returns the first stale directory watch, or an empty path if current.
	static fs::path ChangedWatchedDirectory(const Json& Directories);
	/// Validates the host context and generation manifest before any build.
	static Request ReadRequest(const fs::path& ContextPath, const fs::path& ManifestPath);
	static Json InputList(const std::map<fs::path, std::string>& Inputs);
	/// Hashes the path and content identities in deterministic order.
	static std::string Fingerprint(const std::map<fs::path, std::string>& Inputs);

private:
	static void ValidateGenerationInputs(Request& Request);
};
} // namespace Mod::BuildTool
