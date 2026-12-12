// Copyright (c) 2026 Nelaric Contributors
/** @file ExportNameRules.h
 * @brief Validates names used as stable export identities.
 * @details Part of ModTool's declaration analysis.
 */
#pragma once

#include "Analysis/Declarations/Generation/APIExport.h"
#include "Analysis/Declarations/Generation/ResolvedType.h"

#include <string>
#include <vector>

namespace Mod::HeaderTool
{
/// Forms stable export names and aliases with consistent collision rules.
class ExportNameRules
{
public:
	/** @brief Normalizes the text for the export name rules.
	 * @param Text Text supplied for the current operation.
	 * @return Text result for fold.
	 */
	static std::string Fold(std::string Text);
	/** @brief Assigns the callable name, stable export ID and hashed symbol.
	 * @param API Export whose name and identifiers will be replaced.
	 * @param Type Declaring type supplying the identity prefix.
	 * @param Name Callable name with its original spelling.
	 * @param bOverloaded Append a canonical signature hash to the ID while
	 * preserving the callable name.
	 */
	static void SetName(APIExport& API, const ResolvedType& Type, const std::string& Name, bool bOverloaded = false);
	/** @brief Adds the alias in the export name rules.
	 * @param Aliases Aliases supplied for the current operation.
	 * @param Original Original supplied for the current operation.
	 * @param Type Resolved type supplied to the export name rules.
	 * @param Name Name supplied for the current operation.
	 * @param Source Source supplied for the current operation.
	 */
	static void AddAlias(std::vector<APIExport>& Aliases, const APIExport& Original, const ResolvedType& Type,
	                     const std::string& Name, const std::string& Source);
};
} // namespace Mod::HeaderTool
