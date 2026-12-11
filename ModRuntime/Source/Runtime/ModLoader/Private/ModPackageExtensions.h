// Copyright (c) 2026 Nelaric Contributors
/** @file ModPackageExtensions.h
 * @brief Decodes extension declarations from a package manifest.
 * @details Part of the ModLoader module.
 */
#pragma once

#include "ModLoader.h"

class FJsonObject;

namespace Mod::Loader::Private
{
/** @brief Reads the version range used by Mod loading and mounting.
 * @param Json JSON supplied for the current operation.
 * @param Range Range supplied for the current operation.
 * @return Whether Mod loading and mounting accepted the requested operation.
 */
bool ReadVersionRange(const FJsonObject& Json, FVersionRange& Range);
/** @brief Reads the extensions used by Mod loading and mounting.
 * @param Manifest Manifest supplied for the current operation.
 * @param Result Result record associated with the operation.
 * @return True on success, or false when the operation cannot complete.
 */
bool ReadExtensions(const FJsonObject& Manifest, FLoadResult& Result);
} // namespace Mod::Loader::Private
