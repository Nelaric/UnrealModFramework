// Copyright (c) 2026 Nelaric Contributors
/** @file HookProtocol.h
 * @brief JSON wire records exchanged by Hook generation workflows.
 * @details Part of ModTool's native tool contracts.
 */
#pragma once

#include "HookSource.h"

#include <nlohmann/json.hpp>

/// Encodes and validates the exchange records for Hook source analysis.
namespace Mod::Tools::HookProtocol
{
/** @brief Reads the versioned Hook source request.
 * @param Document A UMF.HookSourceRequest v0 JSON object with UTF-8 paths.
 * @return The decoded request for source analysis.
 * @details Invalid versions, missing fields or wrong field types throw.
 */
HookSourceRequest ReadRequest(const nlohmann::json& Document);
/** @brief Writes result records in input order and preserves optional fields.
 * @param Results Results supplied for the current operation.
 * @return JSON result for write results.
 */
nlohmann::json WriteResults(const std::vector<HookSourceResult>& Results);
} // namespace Mod::Tools::HookProtocol
