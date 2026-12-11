// Copyright (c) 2026 Nelaric Contributors
/** @file PortableNames.h
 * @brief Validates names in the cross-platform SDK layout.
 * @details Part of ModTool's SDK generation and packaging.
 */
#pragma once

#include <string>
#include <string_view>

namespace Mod::SDKTool
{
/// Validates names in the cross-platform SDK layout.
class PortableNames
{
public:
	/** @brief Normalizes the portable names for author SDK generation.
	 * @param Value Text supplied to the portable names.
	 * @return Text result for fold.
	 */
	static std::string Fold(std::string Value);
	/** @brief Rejects identifiers that cannot be used in generated SDK C++.
	 * @param Value Text supplied to the portable names.
	 */
	static void Identifier(std::string_view Value);
	/** @brief Requires a relative public path with unambiguous components.
	 * @param Value Text supplied to the portable names.
	 */
	static void PortablePath(std::string_view Value);
};
} // namespace Mod::SDKTool
