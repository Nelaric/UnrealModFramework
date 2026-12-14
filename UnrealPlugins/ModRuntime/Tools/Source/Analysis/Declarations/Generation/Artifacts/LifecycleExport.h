// Copyright (c) 2026 Nelaric Contributors
/** @file LifecycleExport.h
 * @brief Describes lifecycle exports used by generated host bindings.
 * @details Part of ModTool's declaration analysis.
 */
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
	/// Filesystem location for lifecycle used by the lifecycle export.
	static constexpr const char* LifecyclePath = "Contract/ModLifecycle.json";
	/** @brief Lists the classes included in the lifecycle projection.
	 * @return Class declarations selected for lifecycle export.
	 */
	static std::vector<std::string> ExportedClasses();
	/** @brief Exports the lifecycle declarations for the lifecycle export.
	 * @param Source Filesystem path supplied as source for the lifecycle export.
	 * @return Text result for export lifecycle declarations.
	 */
	static std::string ExportLifecycleDeclarations(const fs::path& Source);
};
} // namespace Mod::HeaderTool
