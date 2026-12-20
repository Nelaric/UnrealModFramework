// Copyright (c) 2026 Nelaric Contributors
/** @file HostContentContract.h
 * @brief Defines the shared identity of a host content snapshot.
 */
#pragma once

#include <nlohmann/json.hpp>
#include <string>

/// Shared validation and hashing for the host build and author SDK.
namespace Mod::Tools
{
/** @brief Hashes the host contract across authoring and runtime platforms.
 * @param Content Snapshot with project and generated API identities.
 * @validation Requires versioned sections, a common engine protocol,
 * a script root and supported target profiles.
 * @return Lowercase SHA-256 over canonical schema and protocol data.
 * Optional plugins and platform-specific catalogs are excluded.
 * @throws std::runtime_error For an invalid or incomplete contract.
 * @throws nlohmann::json::exception For missing fields or malformed values.
 * @note Verify the full resource hash separately before using any
 * platform-specific catalogs.
 */
std::string HostContentDigest(const nlohmann::json& Content);
} // namespace Mod::Tools
