// Copyright (c) 2026 Nelaric Contributors
/** @file Generation.h
 * @brief Coordinates contract generation from one UHT request.
 * @details Part of ModTool's declaration analysis.
 */
#pragma once

#include <filesystem>

namespace Mod::HeaderTool
{
namespace fs = std::filesystem;

/// Coordinates contract generation from one UHT request.
class Generation
{
public:
	/** @brief Publishes generated artifacts for a single UBT target.
	 * @param RequestFile UMF.ModHeaderGenerationRequest v1. Relative paths
	 * are resolved from the directory containing this document.
	 * @details The purpose selects Host output or an SDK contract projection.
	 */
	static void Generate(const fs::path& RequestFile);
};
} // namespace Mod::HeaderTool
