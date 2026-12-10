// Copyright (c) 2026 Nelaric Contributors
/** @file HookProtocol.h */
#pragma once

#include "HookSource.h"

#include <nlohmann/json.hpp>

namespace Mod::Tools::HookProtocol
{
/// Decodes a version 1 Hook request with UTF-8 filesystem paths.
HookSourceRequest ReadRequest(const nlohmann::json& Document);
/// Encodes a version 1 Hook request for the source-tool boundary.
nlohmann::json WriteRequest(const HookSourceRequest& Request);
/// Decodes per-source results, allowing missing originals in validation.
std::vector<HookSourceResult> ReadResults(const nlohmann::json& Document, bool bValidateOnly);
/// Encodes per-source results with replacement code when available.
nlohmann::json WriteResults(const std::vector<HookSourceResult>& Results);
} // namespace Mod::Tools::HookProtocol
