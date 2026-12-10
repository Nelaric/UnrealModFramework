// Copyright (c) 2026 Nelaric Contributors
/** @file TypeIdentity.h */
#pragma once

#include <string>

namespace Mod::HeaderTool
{
/// Maps a C++ type name to the public ID and scope used by the contract.
struct TypeIdentity
{
	std::string CppName;
	std::string Id;
	std::string Scope;
};
} // namespace Mod::HeaderTool
