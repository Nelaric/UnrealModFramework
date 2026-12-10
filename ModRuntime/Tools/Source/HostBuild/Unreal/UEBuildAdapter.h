// Copyright (c) 2026 Nelaric Contributors
/** @file UEBuildAdapter.h */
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
	/// Invalidates UE's UHT dependencies when a generation watch changes.
	static void RefreshUEWatches(const fs::path& ContextSet);
	/// Verifies and records the owning images after UE 5.6's link actions.
	static Json FinalizeUETarget(const fs::path& ContextSet, const fs::path& TargetReceipt);
};
} // namespace Mod::BuildTool
