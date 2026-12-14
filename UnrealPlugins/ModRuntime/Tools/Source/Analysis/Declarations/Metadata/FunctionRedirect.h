// Copyright (c) 2026 Nelaric Contributors
/** @file FunctionRedirect.h
 * @brief Represents a configured redirect between function identities.
 * @details Part of ModTool's declaration analysis.
 */
#pragma once

#include "Analysis/Declarations/Metadata/RedirectFunctionName.h"

#include <string>

namespace Mod::HeaderTool
{
/// An effective UE FunctionRedirects entry and its location in configuration.
struct FunctionRedirect
{
	/// Previous name.
	RedirectFunctionName OldName;
	/// Replacement name with qualifiers inherited from the previous name.
	RedirectFunctionName NewName;
	/// Source INI location used in diagnostics.
	std::string Location;
	/// Effective configuration value.
	std::string Entry;
	/// Whether the redirect uses substring or wildcard matching.
	bool bPattern = false;
	/// Whether the entry explicitly names a replacement.
	bool bHasNewName = false;
};
} // namespace Mod::HeaderTool
