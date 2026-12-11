// Copyright (c) 2026 Nelaric Contributors
/** @file TypeIdentity.h
 * @brief Builds stable identities for generated API types.
 * @details Part of ModTool's declaration analysis.
 */
#pragma once

#include <string>

namespace Mod::HeaderTool
{
/// Maps a C++ type name to the public ID and scope used by the contract.
struct TypeIdentity
{
	/// Records the C++ name selected for the type identity.
	std::string CppName;
	/// Stable resolved type ID written to the generated contract.
	std::string Id;
	/// Records the scope selected for the type identity.
	std::string Scope;
};
} // namespace Mod::HeaderTool
