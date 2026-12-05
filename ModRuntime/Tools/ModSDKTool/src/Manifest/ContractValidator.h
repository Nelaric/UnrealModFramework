// Copyright (c) 2026 Nelaric Contributors
/** @file ContractValidator.h */
#pragma once

#include "ModSDKTool/src/Build/SDKRequest.h"

namespace Mod::SDKTool
{
class ContractValidator
{
public:
	static void ValidateContract(SDKRequest& Request);
	static void ValidateConnectionDescriptor(const SDKRequest& Request);
};
} // namespace Mod::SDKTool
