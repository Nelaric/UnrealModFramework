// Copyright (c) 2026 Nelaric Contributors
/** @file OptionsCheck.h
 * @brief Verifies the option catalog required for declaration analysis.
 * @details Part of ModTool's command-line interface.
 */
#pragma once

#include <filesystem>

namespace Mod::HeaderTool
{
/// Verifies the option catalog required for declaration analysis.
class OptionsCheck
{
public:
	/** @brief Validates that an option snapshot still matches the project's
	 * inputs.
	 * @param ProjectFile Location used for the project.
	 * @param Snapshot Snapshot supplied for the current operation.
	 * @return Check options value produced by the operation.
	 */
	static int CheckOptions(const std::filesystem::path& ProjectFile, const std::filesystem::path& Snapshot);
};
} // namespace Mod::HeaderTool
