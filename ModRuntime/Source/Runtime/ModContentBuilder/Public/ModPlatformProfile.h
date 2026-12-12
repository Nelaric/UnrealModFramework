// Copyright (c) 2026 Nelaric Contributors
/** @file ModPlatformProfile.h
 * @brief Captures ModContentBuilder inputs owned by the running engine.
 */
#pragma once

#include "ModContentBuilder.h"

/// Host capabilities for platform-specific asset generation.
namespace ModContent
{
/** @brief Snapshots render, mesh and audio settings for worker threads.
 * @pre Call on the game thread after the host has loaded its settings.
 * @validation Checks RHI availability before reading device capabilities.
 * @return An owning snapshot. Device fields stay empty without an RHI.
 * @post The caller supplies the platform, architecture, contract digest
 * and container backend before dispatching any builders.
 */
MODCONTENTBUILDER_API FModPlatformProfile CapturePlatformProfile();
} // namespace ModContent
