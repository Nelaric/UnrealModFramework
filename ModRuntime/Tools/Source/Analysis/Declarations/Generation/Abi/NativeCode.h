// Copyright (c) 2026 Nelaric Contributors
/** @file NativeCode.h
 * @brief Describes emitted C++ code used by the native ABI.
 * @details Part of ModTool's declaration analysis.
 */
#pragma once

#include <string>

namespace Mod::HeaderTool
{
/// Supplies source text helpers for rendering the standalone native ABI.
class NativeCode
{
public:
	/** @brief Handles literal for the native code.
	 * @param Value Text supplied to the native code.
	 * @return Text result for literal.
	 */
	static std::string Literal(const std::string& Value);
	/** @brief Returns the upper associated with the native code.
	 * @param Value Text supplied to the native code.
	 * @return Text result for upper.
	 */
	static std::string Upper(std::string Value);
	/** @brief Handles source for the native code.
	 * @param File Location used for the file.
	 * @return Text result for source.
	 */
	static std::string Source(const std::string& File);
};
} // namespace Mod::HeaderTool
