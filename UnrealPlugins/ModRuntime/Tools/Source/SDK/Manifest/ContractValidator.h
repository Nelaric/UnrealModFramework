// Copyright (c) 2026 Nelaric Contributors
/** @file ContractValidator.h
 * @brief Validates contract contents before SDK generation.
 * @details Part of ModTool's SDK generation and packaging.
 */
#pragma once

#include "SDK/Packaging/SDKRequest.h"

namespace Mod::SDKTool
{
/// Validates contract contents before SDK generation.
class ContractValidator
{
public:
	/** @brief Validates portability and identity before generating from a
	 * contract.
	 * @param Request Inputs already selected for this operation.
	 */
	static void ValidateContract(SDKRequest& Request);
	/** @brief Requires a native connection descriptor matching the public
	 * contract.
	 * @param Request Inputs already selected for this operation.
	 */
	static void ValidateConnectionDescriptor(const SDKRequest& Request);
};
} // namespace Mod::SDKTool
