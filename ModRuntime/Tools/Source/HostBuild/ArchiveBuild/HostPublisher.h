// Copyright (c) 2026 Nelaric Contributors
/** @file HostPublisher.h
 * @brief Publishes verified host archive outputs.
 * @details Part of ModTool's host build tools.
 */
#pragma once

#include "HostBuild/ArchiveBuild/Request.h"

#include <filesystem>
#include <map>
#include <string>

namespace Mod::BuildTool
{
namespace fs = std::filesystem;

/// Publishes verified host archive outputs.
class HostPublisher
{
public:
	/** @brief Replaces the archive and commits its successful build receipt last.
	 * @param Request Inputs already selected for this operation.
	 * @param Archive Archive supplied for the current operation.
	 * @param LinkWitness Link witness supplied for the current operation.
	 * @param Dependencies Dependencies supplied for the current operation.
	 */
	static void PublishHostArchive(const Request& Request, const fs::path& Archive, const std::string& LinkWitness,
	                               const std::map<fs::path, std::string>& Dependencies);
};
} // namespace Mod::BuildTool
