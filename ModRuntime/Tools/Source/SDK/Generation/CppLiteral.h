// Copyright (c) 2026 Nelaric Contributors
/** @file CppLiteral.h
 * @brief Renders literal values for generated SDK C++ sources.
 * @details Part of ModTool's SDK generation and packaging.
 */
#pragma once

#include <string>

namespace Mod::SDKTool
{
/// Renders literal values for generated SDK C++ sources.
class CppLiteral
{
public:
	/// Records the line doc selected for the C++ literal.
	inline static const std::string LineDoc = "///";
	/** @brief Quotes a string for inclusion in a generated C++ source file.
	 * @param Value Text supplied to the C++ literal.
	 * @return Text result for literal.
	 */
	static std::string Literal(const std::string& Value);
};
} // namespace Mod::SDKTool
