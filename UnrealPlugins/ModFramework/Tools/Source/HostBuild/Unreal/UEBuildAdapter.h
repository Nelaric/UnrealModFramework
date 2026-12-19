// Copyright (c) 2026 Nelaric Contributors
/** @file UEBuildAdapter.h
 * @brief Adapts tool requests to native Unreal build operations.
 * @details Part of ModTool's host build tools.
 */
#pragma once

#include <filesystem>
#include <nlohmann/json.hpp>

namespace Mod::BuildTool
{
namespace fs = std::filesystem;
using Json = nlohmann::json;

/// Bridges UBT callbacks to generation watches and linked-image receipts.
class UEBuildAdapter
{
public:
	/** @brief Invalidates UE's UHT dependencies when a generation watch changes.
	 * @param ContextSet Context set supplied for the current operation.
	 */
	static void RefreshUEWatches(const fs::path& ContextSet);
	/** @brief Verifies and records the owning images after UE 5.6's link actions.
	 * @param ContextSet Context set supplied for the current operation.
	 * @param TargetReceipt Target receipt supplied for the current operation.
	 * @return Link receipt with per-owner API witnesses and an independent
	 * loader proof for any generation with a content identity.
	 * @throws std::runtime_error If the generated target, receipt or
	 * native images disagree. No new receipt is published on failure.
	 */
	static Json FinalizeUETarget(const fs::path& ContextSet, const fs::path& TargetReceipt);
};
} // namespace Mod::BuildTool
