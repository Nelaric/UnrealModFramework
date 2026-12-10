// Copyright (c) 2026 Nelaric Contributors
/** @file ExportRedirects.h */
#pragma once

#include "Analysis/Declarations/Generation/API.h"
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
	static RedirectFunctionName ReflectedOwner(const ResolvedType& Type);
	static RedirectsByTarget CollectRedirects(const ResolvedType& Type, const RedirectFunctionName& Owner,
	                                          const MetadataOptions& Options);
	static void AddRedirectAliases(std::vector<API>& Aliases, const API& API, const ResolvedType& Type,
	                               const RedirectFunctionName& Owner, const RedirectsByTarget& Targets);

private:
	static bool MatchesOwner(const RedirectFunctionName& Name, const RedirectFunctionName& Owner);
	[[noreturn]] static void FailRedirect(const FunctionRedirect& Redirect, const std::string& Reason);
};
} // namespace Mod::HeaderTool
