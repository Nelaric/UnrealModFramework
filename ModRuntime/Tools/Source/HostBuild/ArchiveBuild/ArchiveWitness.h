// Copyright (c) 2026 Nelaric Contributors
/** @file ArchiveWitness.h
 * @brief Describes the symbols that prove the selected host archive.
 * @details Part of ModTool's host build tools.
 */
#pragma once

#include "HostBuild/ArchiveBuild/Request.h"

#include <string>
#include <string_view>
#include <vector>

namespace Mod::BuildTool
{
/// Describes the symbols that prove the selected host archive.
class ArchiveWitness
{
public:
	/// Records the link witness prefix selected for the archive witness.
	static constexpr std::string_view LinkWitnessPrefix = "UMF_ModHostLink_";
	/** @brief Returns the emitted binding symbols and witness required at link
	 * time.
	 * @param Request Inputs already selected for this operation.
	 * @param Witness Witness supplied for the current operation.
	 * @return The archive symbols selected for native host archive verification.
	 */
	static std::vector<std::string> ArchiveSymbols(const Request& Request, const std::string& Witness);
};
} // namespace Mod::BuildTool
