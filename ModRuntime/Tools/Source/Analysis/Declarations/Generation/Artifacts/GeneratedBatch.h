// Copyright (c) 2026 Nelaric Contributors
/** @file GeneratedBatch.h
 * @brief Groups artifacts belonging to one generation result.
 * @details Part of ModTool's declaration analysis.
 */
#pragma once

#include <map>
#include <nlohmann/json.hpp>
#include <string>

namespace Mod::HeaderTool
{
using Json = nlohmann::json;
/// Type used for files in declaration generation.
using Files = std::map<std::string, std::string>;

/// Owns generated file bytes and the contract identities they implement.
struct GeneratedBatch
{
	/// Records the files selected for the generated batch.
	Mod::HeaderTool::Files Files;
	/// Records the native ABI selected for the generated batch.
	Json NativeABI;
	/// Digest of the contract input.
	std::string ContractHash;
	/// Digest of the projection input.
	std::string ProjectionHash;
	/// Shared host and SDK content identity, empty without a snapshot.
	std::string HostContentDigest;
};
} // namespace Mod::HeaderTool
