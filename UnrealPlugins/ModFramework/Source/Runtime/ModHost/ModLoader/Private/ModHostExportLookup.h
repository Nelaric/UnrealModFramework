// Copyright (c) 2026 Nelaric Contributors
/** @file ModHostExportLookup.h
 * @brief Looks up hard imports not indexed as top-level assets.
 */
#pragma once

#include "ModPackageArchive.h"

/// Private worker interfaces for reading installed package metadata.
namespace Mod::Loader::Private::HostObjects
{
/// Borrowed request for one installed package export.
struct FHostExportQuery
{
	/// Local object path, including every outer below the package.
	const FString& RelativePath;
	/// Receives a successful header match without changing the request.
	FHostObjectImport& Binding;
};

/** @brief Checks the installed export table without loading any object.
 * @param Package Long package name under a known mounted root.
 * @param Backend Container format of the host.
 * @param Queries Unregistered objects in this package.
 * @param Remaining Shared remaining header read allowance in bytes.
 * @param Budget Shared deadline and cancellation state.
 * @param Error Receives a lookup failure or cancellation diagnostic.
 * @pre Run on the preparation worker with validated import chains.
 * @return False for conflicting metadata or an expired budget. A missing
 * export still requires a positive registry or live object match.
 */
bool LookupHostExports(const FString& Package, EBackend Backend, TConstArrayView<FHostExportQuery> Queries,
                       int64& Remaining, FPreparationBudget Budget, FString& Error);
} // namespace Mod::Loader::Private::HostObjects
