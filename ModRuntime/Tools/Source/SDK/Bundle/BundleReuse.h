// Copyright (c) 2026 Nelaric Contributors
/** @file BundleReuse.h
 * @brief Checks whether an existing SDK bundle can be reused.
 * @details Part of ModTool's SDK generation and packaging.
 */
#pragma once

#include "SDK/Packaging/SDKRequest.h"

#include <nlohmann/json.hpp>

namespace Mod::SDKTool
{
using Json = nlohmann::json;

/// Checks whether an existing SDK bundle can be reused.
class BundleReuse
{
public:
	/** @brief Opens a matching published version and returns its recorded result.
	 * @param Request Inputs already selected for this operation.
	 * @return JSON result for reuse bundle.
	 */
	static Json ReuseBundle(const SDKRequest& Request);
};
} // namespace Mod::SDKTool
