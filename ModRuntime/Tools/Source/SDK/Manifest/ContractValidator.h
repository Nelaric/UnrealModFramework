// Copyright (c) 2026 Nelaric Contributors
/** @file ContractValidator.h */
#pragma once

#include "SDK/Packaging/SDKRequest.h"

namespace Mod::SDKTool
{
class ContractValidator
{
public:
	/// Validates portability and identity before generating from a contract.
	static void ValidateContract(SDKRequest& Request);
	/// Requires a native connection descriptor matching the public contract.
	static void ValidateConnectionDescriptor(const SDKRequest& Request);
};
} // namespace Mod::SDKTool
