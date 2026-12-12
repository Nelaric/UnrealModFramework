// Copyright (c) 2026 Nelaric Contributors
/** @file ExportRedirects.h
 * @brief Applies declared redirects when resolving export identities.
 * @details Part of ModTool's declaration analysis.
 */
#pragma once

#include "Analysis/Declarations/Generation/APIExport.h"
#include "Analysis/Declarations/Generation/ResolvedType.h"
#include "Analysis/Declarations/Metadata/FunctionRedirect.h"
#include "Analysis/Declarations/Metadata/MetadataOptions.h"
#include "Analysis/Declarations/Metadata/RedirectFunctionName.h"

#include <map>
#include <string>
#include <vector>

namespace Mod::HeaderTool
{
using RedirectsByTarget = std::multimap<std::string, const FunctionRedirect*>;

/// Matches effective UE redirects to reflected API owners and aliases.
class ExportRedirects
{
public:
	/** @brief Handles reflected owner for the export redirects.
	 * @param Type Resolved type supplied to the export redirects.
	 * @return Redirect function name result for reflected owner.
	 */
	static RedirectFunctionName ReflectedOwner(const ResolvedType& Type);
	/** @brief Collects the redirects for declaration generation.
	 * @param Type Resolved type supplied to the export redirects.
	 * @param Owner Owner whose lifetime or scope governs the operation.
	 * @param Options Options controlling the current operation.
	 * @return Redirects by target result for redirects.
	 */
	static RedirectsByTarget CollectRedirects(const ResolvedType& Type, const RedirectFunctionName& Owner,
	                                          const MetadataOptions& Options);
	/** @brief Adds the redirect aliases in the export redirects.
	 * @param Aliases Aliases supplied for the current operation.
	 * @param API API supplied for the current operation.
	 * @param Type Resolved type supplied to the export redirects.
	 * @param Owner Owner whose lifetime or scope governs the operation.
	 * @param Targets Targets supplied for the current operation.
	 */
	static void AddRedirectAliases(std::vector<APIExport>& Aliases, const APIExport& API, const ResolvedType& Type,
	                               const RedirectFunctionName& Owner, const RedirectsByTarget& Targets);

private:
	/** @brief Checks the current value against owner.
	 * @param Name Name supplied for the current operation.
	 * @param Owner Owner whose lifetime or scope governs the operation.
	 * @return True when the owner condition holds.
	 */
	static bool MatchesOwner(const RedirectFunctionName& Name, const RedirectFunctionName& Owner);
	/** @brief Handles fail redirect for the export redirects.
	 * @param Redirect Redirect supplied for the current operation.
	 * @param Reason Reason supplied for the current operation.
	 */
	[[noreturn]] static void FailRedirect(const FunctionRedirect& Redirect, const std::string& Reason);
};
} // namespace Mod::HeaderTool
