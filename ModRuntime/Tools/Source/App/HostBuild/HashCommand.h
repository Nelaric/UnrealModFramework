// Copyright (c) 2026 Nelaric Contributors
/** @file HashCommand.h
 * @brief Exposes file hashing through the host-build CLI.
 * @details Part of ModTool's command-line interface.
 */
#pragma once

#include "App/HostBuild/CommandArguments.h"

namespace Mod::BuildTool
{
/// Provides file hashing through the host-build CLI.
class HashCommand
{
public:
	/** @brief Writes a digest result used to verify source and artifact
	 * identities.
	 * @param Command Command supplied for the current operation.
	 * @return Hash input value produced by the operation.
	 */
	static int HashInput(const CommandArguments& Command);
};
} // namespace Mod::BuildTool
