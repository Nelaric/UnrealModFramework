// Copyright (c) 2026 Nelaric Contributors
/** @file HookProtocol.h
 * @brief JSON wire records exchanged by Hook generation workflows.
 */
#pragma once

#include "HookSource.h"

#include <nlohmann/json.hpp>

namespace Mod::Tools::HookProtocol
{
/** @brief Reads the versioned Hook source request.
 * @param Document A UMF.HookSourceRequest v1 JSON object with UTF-8 paths.
 * @return The decoded request for source analysis.
 * @details Invalid versions, missing fields or wrong field types throw.
 */
HookSourceRequest ReadRequest(const nlohmann::json& Document);
/// Encodes the source request in the current v1 format with UTF-8 paths.
nlohmann::json WriteRequest(const HookSourceRequest& Request);
/** @brief Reads the source analysis result records in document order.
 * @param Document JSON array emitted by Hook source analysis.
 * @param bValidateOnly Whether the original source field may be omitted.
 * @return Source records with any optional rewrite contents.
 */
std::vector<HookSourceResult> ReadResults(const nlohmann::json& Document, bool bValidateOnly);
/// Writes result records in input order and preserves optional fields.
nlohmann::json WriteResults(const std::vector<HookSourceResult>& Results);
} // namespace Mod::Tools::HookProtocol
