// Copyright (c) 2026 Nelaric Contributors
/** @file BuildProgress.h
 * @brief Reports progress from SDK packaging steps.
 * @details Part of ModTool's SDK generation and packaging.
 */
#pragma once

#include <string_view>

namespace Mod::SDKTool
{
/// Reports progress from SDK packaging steps.
class BuildProgress
{
public:
	/** @brief Reports a named build status to stderr.
	 * @param Stage Dispatch stage at which the callback or action applies.
	 * @param Message Text reported to the caller or diagnostic consumer.
	 */
	static void ReportStage(std::string_view Stage, std::string_view Message);
};
} // namespace Mod::SDKTool
