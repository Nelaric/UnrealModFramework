// Copyright (c) 2026 Nelaric Contributors
#pragma once

#include "Containers/UnrealString.h"

class FJsonObject;

namespace Mod::RuntimeEditor
{
/// Compares the loaded image identities to the UBT-owned module files.
bool CheckLoadedEditorModules(const FJsonObject& Expected, const FString& Engine, bool bReloaded, FString& OutReason);
} // namespace Mod::RuntimeEditor
