// Copyright (c) 2026 Nelaric Contributors
/** @file BlueprintBehaviorWriter.h */
#pragma once

#include "SDK/Manifest/JsonDocument.h"

#include <filesystem>
#include <string>

namespace Mod::SDKTool
{
/// Writes reflected behavior types for both host and authoring SDKs.
void WriteBlueprintBehaviors(const Json& Contract, const std::string& Plugin, const std::string& APIMacro,
                             const std::filesystem::path& Module, bool bGameHost);
} // namespace Mod::SDKTool
