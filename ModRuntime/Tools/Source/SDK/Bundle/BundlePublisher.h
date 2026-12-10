// Copyright (c) 2026 Nelaric Contributors
/** @file BundlePublisher.h */
#pragma once

#include "SDK/Packaging/SDKRequest.h"

#include <functional>

namespace Mod::SDKTool
{
class BundlePublisher
{
public:
	/**
	 * @brief Rebuilds the SDK in its fixed directory.
	 * @pre The callback must commit Manifest.json after writing and validating
	 * all output.
	 * @note The preceding publication is restored on build failure. The next
	 * invocation recovers an interrupted refresh using its on-disk journal.
	 */
	static Json BuildCurrent(const fs::path& Output, const std::function<Json()>& Build);
};
} // namespace Mod::SDKTool
