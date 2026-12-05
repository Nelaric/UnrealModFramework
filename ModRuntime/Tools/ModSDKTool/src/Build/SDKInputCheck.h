// Copyright (c) 2026 Nelaric Contributors
/** @file SDKInputCheck.h */
#pragma once

#include "ModSDKTool/src/Build/SDKRequest.h"

namespace Mod::SDKTool
{
class SDKInputCheck
{
public:
	static void CheckInputs(const SDKRequest& Request);
};
} // namespace Mod::SDKTool
