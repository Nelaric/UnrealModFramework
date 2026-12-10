// Copyright (c) 2026 Nelaric Contributors
/** @file NativeSDKWriter.h */
#pragma once

#include "SDK/Packaging/SDKRequest.h"

namespace Mod::SDKTool
{
/// Publishes standalone C++ authoring headers and the existing C ABI client.
void WriteNativeSDK(const SDKRequest& Request, const fs::path& Directory);
} // namespace Mod::SDKTool
