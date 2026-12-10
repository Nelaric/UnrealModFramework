// Copyright (c) 2026 Nelaric Contributors
/** @file LifecycleExport.h */
#pragma once

#include <filesystem>
#include <string>
#include <vector>

namespace Mod::HeaderTool
{
namespace fs = std::filesystem;

/// Extracts the declarations used to generate native lifecycle binding.
class LifecycleExport
{
public:
	static constexpr const char* LifecyclePath = "Contract/ModLifecycle.json";
	static std::vector<std::string> ExportedClasses(const fs::path& Source);
	static std::string ExportLifecycleDeclarations(const fs::path& Source, int& Version);
};
} // namespace Mod::HeaderTool
