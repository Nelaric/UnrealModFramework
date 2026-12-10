// Copyright (c) 2026 Nelaric Contributors
/** @file NativeSignature.h */
#pragma once

#include "Analysis/Declarations/Generation/API.h"
#include "Analysis/Declarations/Generation/APIType.h"

#include <string>

namespace Mod::HeaderTool
{
/// Maps exported C++ signatures to the generated C ABI signatures.
class NativeSignature
{
public:
	static std::string Scalar(const APIType& Type);
	static bool IsBlueprintScalar(const APIType& Type);
	static std::string Parameters(const API& API, bool bNames);
	static std::string Arguments(const API& API, bool bSource);
	static std::string Member(const API& API);
};
} // namespace Mod::HeaderTool
