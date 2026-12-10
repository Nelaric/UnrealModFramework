// Copyright (c) 2026 Nelaric Contributors
/** @file DevelopmentEditorResources.h
 * @brief Accesses embedded resources for the development plugin.
 * @details Part of ModTool's SDK generation and packaging.
 */
#pragma once

#include <cstddef>
#include <span>
#include <string_view>

namespace Mod::SDKTool
{
/// An installed SDK path and its exact embedded file bytes.
struct EmbeddedResource
{
	/// Filesystem location for relative used by the embedded resource.
	std::string_view RelativePath;
	/// Byte contents consumed by the operation.
	const unsigned char* Bytes;
	/// Records the size selected for the embedded resource.
	std::size_t Size;
};

/** @brief Borrows the embedded resource table for the lifetime of the process.
 * @return The development editor resources selected for author SDK
 * generation.
 */
std::span<const EmbeddedResource> GetDevelopmentEditorResources();
} // namespace Mod::SDKTool
