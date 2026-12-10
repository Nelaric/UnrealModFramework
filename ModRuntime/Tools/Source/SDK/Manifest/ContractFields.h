// Copyright (c) 2026 Nelaric Contributors
/** @file ContractFields.h */
#pragma once

#include <nlohmann/json.hpp>

namespace Mod::SDKTool
{
using Json = nlohmann::json;

class ContractFields
{
public:
	/// Selects the adapter ABI identity key for the contract version.
	static const char* AdapterABIKey(const Json& Document);
};
} // namespace Mod::SDKTool
