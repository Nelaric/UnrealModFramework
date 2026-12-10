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
 * @param Document A UMF.HookSourceRequest v1 JSON object with UTF-8 paths.
 * @return The decoded request for source analysis.
 * @details Invalid versions, missing fields or wrong field types throw.
 */
HookSourceRequest ReadRequest(const nlohmann::json& Document);
/** @brief Encodes the source request in the current v1 format with UTF-8
 * paths.
 * @param Request Inputs already selected for this operation.
 * @return JSON result for write request.
 */
nlohmann::json WriteRequest(const HookSourceRequest& Request);
/** @brief Reads the source analysis result records in document order.
 * @param Document JSON array emitted by Hook source analysis.
 * @param bValidateOnly Whether the original source field may be omitted.
 * @return Source records with any optional rewrite contents.
 */
std::vector<HookSourceResult> ReadResults(const nlohmann::json& Document, bool bValidateOnly);
/** @brief Writes result records in input order and preserves optional fields.
 * @param Results Results supplied for the current operation.
 * @return JSON result for write results.
 */
nlohmann::json WriteResults(const std::vector<HookSourceResult>& Results);
} // namespace Mod::Tools::HookProtocol
