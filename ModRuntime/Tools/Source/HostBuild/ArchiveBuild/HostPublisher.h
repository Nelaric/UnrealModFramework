// Copyright (c) 2026 Nelaric Contributors
/** @file HostPublisher.h */
#pragma once

#include "HostBuild/ArchiveBuild/Request.h"

#include <filesystem>
#include <map>
#include <string>

namespace Mod::BuildTool
{
namespace fs = std::filesystem;

class HostPublisher
{
public:
	/// Replaces the archive and commits its successful build receipt last.
	static void PublishHostArchive(const Request& Request, const fs::path& Archive, const std::string& LinkWitness,
	                               const std::map<fs::path, std::string>& Dependencies);
};
} // namespace Mod::BuildTool
