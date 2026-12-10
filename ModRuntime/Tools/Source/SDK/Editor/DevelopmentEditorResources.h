// Copyright (c) 2026 Nelaric Contributors
/** @file DevelopmentEditorResources.h */
#pragma once

#include <cstddef>
#include <span>
#include <string_view>

namespace Mod::SDKTool
{
/// An installed SDK path and its exact embedded file bytes.
struct EmbeddedResource
{
	std::string_view RelativePath;
	const unsigned char* Bytes;
	std::size_t Size;
};

/// Borrows the embedded resource table for the lifetime of the process.
std::span<const EmbeddedResource> GetDevelopmentEditorResources();
} // namespace Mod::SDKTool
