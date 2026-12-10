// Copyright (c) 2026 Nelaric Contributors
/** @file ScanCommand.h */
#pragma once

#include <filesystem>

namespace Mod::HeaderTool
{
class ScanCommand
{
public:
	/// Scans a project and writes its export-macro report as JSON to stdout.
	static int RunScan(const std::filesystem::path& Project, const std::filesystem::path& Snapshot);
};
} // namespace Mod::HeaderTool
