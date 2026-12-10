// Copyright (c) 2026 Nelaric Contributors
/** @file HostContext.h
 * @brief Records the input context required to reproduce a host build.
 * @details Part of ModTool's host build tools.
 */
#pragma once

#include <filesystem>
#include <string>

namespace Mod::BuildTool
{
namespace fs = std::filesystem;

/// Records the input context required to reproduce a host build.
class HostContext
{
public:
	/** @brief Hashes the parsed, sorted JSON context used by generated manifests.
	 * @param Context Context supplied for the current operation.
	 * @return Text result for hash host context.
	 */
	static std::string HashHostContext(const fs::path& Context);
};
} // namespace Mod::BuildTool
