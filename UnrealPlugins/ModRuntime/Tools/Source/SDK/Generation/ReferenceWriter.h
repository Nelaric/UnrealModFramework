// Copyright (c) 2026 Nelaric Contributors
/** @file ReferenceWriter.h
 * @brief Writes the API reference shipped with the author SDK.
 * @details Part of ModTool's SDK generation and packaging.
 */
#pragma once

#include <sstream>
#include <string>

namespace Mod::SDKTool
{
/// Writes the API reference shipped with the author SDK.
class ReferenceWriter
{
public:
	/** @brief Renders the typed reference and resolution methods of a behavior.
	 * @param Header Header supplied for the current operation.
	 * @param Name Name supplied for the current operation.
	 * @param SecondName Second name supplied for the current operation.
	 * @param APIMacro API macro supplied for the current operation.
	 */
	static void WriteReference(std::ostringstream& Header, const std::string& Name, const std::string& SecondName,
	                           const std::string& APIMacro);
};
} // namespace Mod::SDKTool
