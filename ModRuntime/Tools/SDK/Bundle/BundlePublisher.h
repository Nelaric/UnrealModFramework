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
	/** @brief Rebuilds the SDK in its fixed output directory.
	 * @pre The caller holds the publication lock; Build writes to Output.
	 * @return The result yielded by Build on success.
	 * @details The nearby recovery journal records files moved out of Output.
	 * A failed build triggers recovery; a later build can resume recovery.
	 */
	static Json BuildCurrent(const fs::path& Output, const std::function<Json()>& Build);
};
} // namespace Mod::SDKTool
