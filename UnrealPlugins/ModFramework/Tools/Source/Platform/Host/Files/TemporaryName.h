// Copyright (c) 2026 Nelaric Contributors
/** @file TemporaryName.h
 * @brief Allocates names for temporary native tool outputs.
 * @details Part of ModTool's platform adapters.
 */
#pragma once

#include <string>

namespace Mod::BuildTool
{
/// Allocates names for temporary native tool outputs.
class TemporaryName
{
public:
	/** @brief Returns a process-local unique suffix for owned temporary paths.
	 * @return Text result for unique suffix.
	 */
	static std::string UniqueSuffix();
};
} // namespace Mod::BuildTool
