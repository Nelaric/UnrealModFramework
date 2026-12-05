// Copyright (c) 2026 Nelaric Contributors
#pragma once

#include "ModLoader.h"

class FJsonObject;

namespace Mod::Loader::Private
{
bool ReadVersionRange(const FJsonObject& Json, FVersionRange& Range);
bool ReadExtensions(const FJsonObject& Manifest, FLoadResult& Result);
} // namespace Mod::Loader::Private
