// Copyright (c) 2026 Nelaric Contributors
/** @file HostLinkHeader.h
 * @brief Emits the declarations used to witness native Hook links.
 * @details Part of ModTool's command-line interface.
 */
#pragma once

#include <string>
#include <span>

namespace Mod::SourceTool
{
/// Emits the declarations used to witness native Hook links.
class HostLinkHeader
{
public:
	/** @brief Writes the witness declaration for the module's native link step.
	 * @param Owner Owner whose lifetime or scope governs the operation.
	 * @param Destination Destination supplied for the current operation.
	 * @param HookWitnesses Hook witnesses supplied for the current operation.
	 */
	static void GenerateHostLink(const std::string& Owner, const std::string& Destination,
	                             std::span<const std::string> HookWitnesses);
};
} // namespace Mod::SourceTool
