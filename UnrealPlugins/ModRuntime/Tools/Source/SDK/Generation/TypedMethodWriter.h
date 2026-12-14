// Copyright (c) 2026 Nelaric Contributors
/** @file TypedMethodWriter.h
 * @brief Renders typed author-facing methods from the contract.
 * @details Part of ModTool's SDK generation and packaging.
 */
#pragma once

#include <map>
#include <nlohmann/json.hpp>
#include <sstream>
#include <string>

namespace Mod::SDKTool
{
using Json = nlohmann::json;

/// Renders typed author-facing methods from the contract.
class TypedMethodWriter
{
public:
	/** @brief Renders a Blueprint-callable bridge to one resolved native API.
	 * @param Header Header supplied for the current operation.
	 * @param Source Source supplied for the current operation.
	 * @param API API supplied for the current operation.
	 * @param Types Types supplied for the current operation.
	 * @param Context Context supplied for the current operation.
	 * @param Outcome Destination for the outcome.
	 * @param LibraryClass Library class supplied for the current operation.
	 * @param APIMacro API macro supplied for the current operation.
	 * @param Plugin Plugin supplied for the current operation.
	 * @param ViewSignatures View signatures supplied for the current operation.
	 */
	static void WriteTypedMethod(std::ostringstream& Header, std::ostringstream& Source, const Json& API,
	                             const std::map<std::string, std::string>& Types, const std::string& Context,
	                             const std::string& Outcome, const std::string& LibraryClass,
	                             const std::string& APIMacro, const std::string& Plugin,
	                             const std::map<std::string, std::string>* ViewSignatures);

	/** @brief Returns the native scalar associated with the typed method writer.
	 * @param Type Text supplied to the typed method writer.
	 * @return Text result for native scalar.
	 */
	static std::string NativeScalar(const std::string& Type);
};
} // namespace Mod::SDKTool
