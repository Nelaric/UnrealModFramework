// Copyright (c) 2026 Nelaric Contributors
/** @file UETargetReceipt.h */
#pragma once

#include "HostBuild/ArchiveBuild/Request.h"

#include <filesystem>
#include <nlohmann/json.hpp>
#include <string_view>

namespace Mod::BuildTool
{
namespace fs = std::filesystem;
using Json = nlohmann::json;

class UETargetReceipt
{
public:
	/// Checks the owning binary against the build products in the UE receipt.
	static void RequireUEBinary(const Request& Request, const Json& TargetReceipt, const fs::path& ProjectRoot);

	/// Resolves a product path relative to the UE project when needed.
	static fs::path UEProductPath(const fs::path& ProjectRoot, std::string_view Path);
};
} // namespace Mod::BuildTool
