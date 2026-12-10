// Copyright (c) 2026 Nelaric Contributors
/** @file Request.h
 * @brief Carries the inputs requested for a native host build.
 * @details Part of ModTool's host build tools.
 */
#pragma once

#include <filesystem>
#include <map>
#include <nlohmann/json.hpp>
#include <string>
#include <vector>

namespace Mod::BuildTool
{
namespace fs = std::filesystem;
using Json = nlohmann::json;

/// Resolved build inputs, recipes and artifact paths for one host variant.
struct Request
{
	/// Filesystem location for context used by the request.
	fs::path ContextPath;
	/// Filesystem location for manifest used by the request.
	fs::path ManifestPath;
	/// Filesystem location for root used by the request.
	fs::path Root;
	/// Filesystem location for working used by the request.
	fs::path WorkingDirectory;
	/// Filesystem location for library used by the request.
	fs::path Library;
	/// Filesystem location for receipt used by the request.
	fs::path Receipt;
	/// Records the context selected for the request.
	Json Context;
	/// Records the manifest selected for the request.
	Json Manifest;
	/// Digest of the context input.
	std::string ContextHash;
	/// Identifier used by the request to match the generation.
	std::string GenerationId;
	/// Digest of the native ABI input.
	std::string NativeABIHash;
	/// Owner whose lifetime or scope governs the operation.
	std::string Owner;
	/// Records the anchor selected for the request.
	std::string Anchor;
	/// Target platform used to select compatible artifacts.
	std::string Platform;
	/// CPU architecture that the selected build targets.
	std::string Architecture;
	/// Collection of sources tracked by the request.
	std::vector<fs::path> Sources;
	/// Collection of required symbols tracked by the request.
	std::vector<std::string> RequiredSymbols;
	/// Records the required bindings selected for the request.
	Json RequiredBindings = Json::array();
	/// Records the public artifacts selected for the request.
	Json PublicArtifacts = Json::array();
	/// Records the owning binary selected for the request.
	Json OwningBinary = nullptr;
	/// Filesystem location for binary used by the request.
	fs::path BinaryPath;
	/// Flag consulted when handling PE link witness in the request.
	bool bPeLinkWitness = false;
	/// Lookup table for inputs maintained by the request.
	std::map<fs::path, std::string> Inputs;
	/// Lookup table for environment maintained by the request.
	std::map<std::string, std::string> Environment;
	/// Digest of the environment input.
	std::string EnvironmentHash;
};
} // namespace Mod::BuildTool
