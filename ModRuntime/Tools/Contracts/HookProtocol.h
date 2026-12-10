// Copyright (c) 2026 Nelaric Contributors
#pragma once

#include "HookSource.h"

#include <nlohmann/json.hpp>

namespace Mod::Tools::HookProtocol
{
HookSourceRequest ReadRequest(const nlohmann::json& Document);
nlohmann::json WriteRequest(const HookSourceRequest& Request);
std::vector<HookSourceResult> ReadResults(const nlohmann::json& Document, bool bValidateOnly);
nlohmann::json WriteResults(const std::vector<HookSourceResult>& Results);
} // namespace Mod::Tools::HookProtocol
