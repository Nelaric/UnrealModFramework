// Copyright (c) 2026 Nelaric Contributors
/** @file MetadataOptionsRefreshRequired.h
 * @brief Signals when the option catalog needs to be regenerated.
 * @details Part of ModTool's declaration analysis.
 */
#pragma once

#include <stdexcept>
#include <string>

namespace Mod::HeaderTool
{
/// A missing or outdated snapshot can be exported again by UE.
class MetadataOptionsRefreshRequired : public std::runtime_error
{
public:
	/** @brief Initializes a metadata options refresh required for declaration
	 * metadata validation.
	 * @param InReason In reason supplied for the current operation.
	 * @param Hint Hint supplied for the current operation.
	 */
	MetadataOptionsRefreshRequired(std::string InReason, const char* Hint);

	/// The diagnostic without manual refresh instructions.
	const std::string Reason;
};
} // namespace Mod::HeaderTool
