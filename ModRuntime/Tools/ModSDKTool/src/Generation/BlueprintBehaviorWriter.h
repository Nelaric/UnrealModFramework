// Copyright (c) 2026 Nelaric Contributors
/** @file BlueprintBehaviorWriter.h */
#pragma once

#include "ModSDKTool/src/Generation/WrapperErrors.h"
#include "ModSDKTool/src/Manifest/JsonDocument.h"

#include <filesystem>
#include <string>

namespace Mod::SDKTool
{
/// Writes the UE-reflected behavior classes shared by the host and authoring SDKs.
void WriteBlueprintBehaviors(const Json& Contract, const std::string& Plugin, const std::string& APIMacro,
                             const std::filesystem::path& Module, const WrapperErrors& Errors, bool bGameHost);
} // namespace Mod::SDKTool
