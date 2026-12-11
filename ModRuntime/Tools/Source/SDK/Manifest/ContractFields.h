// Copyright (c) 2026 Nelaric Contributors
/** @file ContractFields.h
 * @brief Reads the fields used by the SDK contract schema.
 * @details Part of ModTool's SDK generation and packaging.
 */
#pragma once

#include <nlohmann/json.hpp>

namespace Mod::SDKTool
{
using Json = nlohmann::json;

/// Loads the fields used by the SDK contract schema.
class ContractFields
{
public:
	/** @brief Selects the adapter ABI identity key for the contract version.
	 * @param Document Parsed JSON document containing the fields consumed by this
	 * operation.
	 * @return Text result for adapter ABI key.
	 */
	static const char* AdapterABIKey(const Json& Document);
};
} // namespace Mod::SDKTool
