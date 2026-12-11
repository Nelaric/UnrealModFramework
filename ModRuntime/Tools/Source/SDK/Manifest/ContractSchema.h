// Copyright (c) 2026 Nelaric Contributors
/** @file ContractSchema.h
 * @brief Describes the supported declaration contract structure.
 * @details Part of ModTool's SDK generation and packaging.
 */
#pragma once

#include <nlohmann/json.hpp>

namespace Mod::SDKTool
{
using Json = nlohmann::json;

/// Describes the supported declaration contract structure.
class ContractSchema
{
public:
	/** @brief Checks the connection descriptor format and schema version.
	 * @param Document Parsed JSON document containing the fields consumed by this
	 * operation.
	 */
	static void RequireClientABIFormat(const Json& Document);
	/** @brief Returns the identity key for the accepted schema version.
	 * @param Document Parsed JSON document containing the fields consumed by this
	 * operation.
	 * @param Key Key used to identify the entry within the current scope.
	 * @return Text result for contract identity key.
	 */
	static const char* ContractIdentityKey(const Json& Document, const char* Key);
};
} // namespace Mod::SDKTool
