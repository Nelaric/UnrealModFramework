// Copyright (c) 2026 Nelaric Contributors
/** @file BlueprintDiscovery.h
 * @brief Finds Blueprint assets used as inputs to metadata export.
 * @details Part of the ExportCodeGenerator module.
 */
#pragma once

#include "AssetRegistry/AssetData.h"
#include "Containers/Array.h"
#include "Containers/Set.h"
#include "UObject/NameTypes.h"

class IAssetRegistry;
class UBlueprint;

namespace Mod::ExportCodeGenerator
{
/** @brief Returns the export content roots associated with the export code
 * generator.
 * @return The export content roots selected for the ExportCodeGenerator
 * module.
 */
TArray<FString> GetExportContentRoots();
/** @brief Looks up the export candidates used by the export code generator.
 * @param Registry Registry supplied for the current operation.
 * @param Roots Roots supplied for the current operation.
 * @param bRescan Whether to apply the rescan behavior.
 * @return The export candidates selected for the ExportCodeGenerator module.
 */
TArray<FAssetData> FindExportCandidates(IAssetRegistry& Registry, const TArray<FString>& Roots, bool bRescan);
/** @brief Resolves the export owner for the export code generator.
 * @param Blueprint Blueprint supplied for the current operation.
 * @param ExplicitOwner Explicit owner supplied for the current operation.
 * @return Text result for export owner.
 */
FName ResolveExportOwner(const UBlueprint& Blueprint, FName ExplicitOwner);
} // namespace Mod::ExportCodeGenerator
